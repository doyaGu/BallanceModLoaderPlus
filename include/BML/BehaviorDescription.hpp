#pragma once

#include <BML/Behavior.h>
#include <BML/Detail/Api.hpp>
#include <concepts>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace BML {
using Guid = BML_BehaviorGuid;
enum class OwnerPolicy : uint32_t {
    Optional = BML_BEHAVIOR_OWNER_OPTIONAL,
    Target = BML_BEHAVIOR_OWNER_TARGET,
    Required = BML_BEHAVIOR_OWNER_REQUIRED
};

namespace BehaviorDetail {
using Table = BML_BehaviorInterface;
using Id = BML_BehaviorHandle;

inline const Table *Api() noexcept {
    return Detail::Bind<Table>(
        BML_BEHAVIOR_INTERFACE_ID, BML_BEHAVIOR_INTERFACE_MAJOR, sizeof(Table),
        +[](const Table *t) { return BML_BehaviorCheck(t) == BML_OK; });
}

// Keys are only borrowed during a call. Keep string_view slices terminated.
class Key {
    uint32_t index = 0;
    std::optional<std::string> name;

public:
    template <std::integral I>
    Key(I n) : index(std::in_range<uint32_t>(n) ? uint32_t(n) : UINT32_MAX) {}

    Key(std::string_view text) : name(text) {}

    Key(const std::string &text) : name(text) {}

    Key(const char *text) : index(text ? 0 : UINT32_MAX) {
        if (text)
            name.emplace(text);
    }

    bool Valid() const { return name ? Detail::IsText(*name) : index != UINT32_MAX; }

    BML_BehaviorKey Borrow() const { return {index, name ? name->c_str() : nullptr}; }
};

template <class T> Guid Type() {
    if constexpr (std::is_same_v<T, float>)
        return BML_BehaviorFloatType();
    else if constexpr (std::is_same_v<T, int32_t>)
        return BML_BehaviorIntType();
    else if constexpr (std::is_same_v<T, bool>)
        return BML_BehaviorBoolType();
    else if constexpr (std::is_same_v<T, BML_ObjectRef>)
        return BML_BehaviorObjectType();
    else if constexpr (std::is_same_v<T, std::vector<BML_ObjectRef>>)
        return BML_BehaviorObjectArrayType();
    else if constexpr (std::is_same_v<T, BML_Vec2>)
        return BML_BehaviorVec2Type();
    else if constexpr (std::is_same_v<T, BML_Rect>)
        return BML_BehaviorRectType();
    else if constexpr (std::is_same_v<T, BML_Vec3>)
        return BML_BehaviorVec3Type();
    else if constexpr (std::is_same_v<T, std::string>)
        return BML_BehaviorStringType();
    else
        static_assert(!sizeof(T), "Unsupported Behavior value type");
}

template <class T, class Fn> int WithValue(const T &v, Fn fn) {
    if constexpr (std::is_same_v<T, BML_BehaviorValue>)
        return fn(v);
    else if constexpr (std::is_convertible_v<const T &, std::string_view>) {
        if constexpr (std::is_pointer_v<T>)
            if (!v)
                return BML_ERROR_INVALID_PARAMETER;
        std::string_view s(v);
        return fn(BML_BehaviorValue{Type<std::string>(), s.data(), s.size()});
    } else if constexpr (std::is_same_v<T, bool>) {
        uint32_t flag = v;
        return fn(BML_BehaviorValue{Type<bool>(), &flag, sizeof flag});
    } else if constexpr (std::is_same_v<T, std::vector<BML_ObjectRef>>) {
        return fn(BML_BehaviorValue{Type<T>(), v.data(), v.size() * sizeof(BML_ObjectRef)});
    } else
        return fn(BML_BehaviorValue{Type<T>(), &v, sizeof v});
}

// The GUID is the semantic type. Only an explicit tag may select its
// storage representation. Unknown scalar extensions use opaque 32-bit bits,
// validated against the CK registry before any live access.
inline Guid StorageType(Guid type) {
    auto is = [&](Guid g) { return type.Data1 == g.Data1 && type.Data2 == g.Data2; };
    if (is(BML_BehaviorKeyType()) || is(BML_BehaviorAttributeType()) ||
        is(BML_BehaviorFontType()) || is(BML_BehaviorClassIdType()) ||
        is(BML_BehaviorTextFlagsType()) || is(BML_BehaviorAlignmentType()))
        return BML_BehaviorIntType();
    if (is(BML_BehaviorPercentageType()) || is(BML_BehaviorTimeType()) ||
        is(BML_BehaviorAngleType()))
        return BML_BehaviorFloatType();
    if (is(BML_BehaviorMessageType()))
        return BML_BehaviorStringType();
    if (is(BML_BehaviorEntityType()))
        return BML_BehaviorObjectType();
    if (is(BML_BehaviorFloatType()) || is(BML_BehaviorIntType()) ||
        is(BML_BehaviorBoolType()) || is(BML_BehaviorObjectType()) ||
        is(BML_BehaviorObjectArrayType()) || is(BML_BehaviorStringType()) ||
        is(BML_BehaviorVec2Type()) || is(BML_BehaviorVec3Type()) || is(BML_BehaviorRectType()))
        return type;
    return {};
}

inline bool Accepts(Guid type, Guid source) {
    auto layout = StorageType(type);
    return (type.Data1 || type.Data2) && layout.Data1 == source.Data1 && layout.Data2 == source.Data2;
}

template <class T> bool CanRead(Guid type) {
    if constexpr (std::is_same_v<T, uint32_t>)
        return Accepts(type, {});
    else
        return Accepts(type, Type<T>());
}
} // namespace BehaviorDetail

class Value {
    Guid type{};
    std::vector<unsigned char> bytes;
    int status = BML_ERROR_TYPE_MISMATCH;

public:
    template <class T> static Value As(Guid type, const T &input) {
        Value result;
        auto copy = [&](const BML_BehaviorValue &raw) -> int {
            if (!BehaviorDetail::Accepts(type, raw.Type))
                return BML_ERROR_TYPE_MISMATCH;
            if (raw.Size && !raw.Data)
                return BML_ERROR_INVALID_PARAMETER;
            result.type = type;
            result.bytes.resize(raw.Size);
            if (raw.Size)
                std::memcpy(result.bytes.data(), raw.Data, raw.Size);
            return BML_OK;
        };
        if constexpr (std::is_same_v<T, uint32_t>)
            result.status = copy({{}, &input, sizeof input});
        else
            result.status = BehaviorDetail::WithValue(input, copy);
        return result;
    }

    template <class F> int Visit(F fn) const {
        return status ? status : fn(BML_BehaviorValue{type, bytes.data(), bytes.size()});
    }
};

namespace BehaviorDetail {
template <class Fn> int WithValue(const Value &v, Fn fn) {
    return v.Visit(fn);
}

// A handle retains its token even for pure graph symbols (context zero).
class Handle {
public:
    const Table *table = nullptr;
    BML_ModContextHandle ctx = 0;
    Id id = 0;
    int status = BML_ERROR_INVALID_HANDLE;
    bool borrowed = false;
    uint64_t generation = 0;

    Handle() = default;

    Handle(const Table *api, BML_ModContextHandle c, Id h, int rc, uint64_t gen = 0)
        : table(api), ctx(c), id(h), status(rc), generation(gen) {}

    // Callback arguments remain owned by the host. Only an explicit copy
    // extends their lifetime beyond the call.
    static Handle Borrow(const Table *api, BML_ModContextHandle c, Id id, uint64_t generation = 0) {
        Handle view(api, c, id, BML_OK, generation);
        view.borrowed = true;
        return view;
    }

    Handle(const Handle &other)
        : table(other.table), ctx(other.ctx), status(other.status), generation(other.generation) {
        if (status || !other.id)
            return;
        if ((status = table->Retain(ctx, other.id)) == BML_OK)
            id = other.id;
    }

    Handle(Handle &&other) noexcept
        : table(other.table), ctx(other.ctx), id(std::exchange(other.id, 0)),
          status(std::exchange(other.status, BML_ERROR_INVALID_HANDLE)), borrowed(other.borrowed),
          generation(other.generation) {}

    Handle &operator=(Handle other) noexcept {
        std::swap(table, other.table);
        std::swap(ctx, other.ctx);
        std::swap(id, other.id);
        std::swap(status, other.status);
        std::swap(borrowed, other.borrowed);
        std::swap(generation, other.generation);
        return *this;
    }

    ~Handle() {
        if (id && !borrowed)
            table->Release(ctx, id);
    }
};

template <class T, class Reader> Result<T> Read(Reader read) {
    using R = Result<T>;
    if constexpr (std::is_same_v<T, std::string> || std::is_same_v<T, std::vector<BML_ObjectRef>>) {
        constexpr size_t width = sizeof(typename T::value_type);
        size_t size{};
        if (int rc = read(nullptr, size))
            return R::Failure(rc);
        if (size % width)
            return R::Failure(BML_ERROR_TYPE_MISMATCH);
        T value(size / width, typename T::value_type{});
        if (int rc = read(value.data(), size))
            return R::Failure(rc);
        if (size % width)
            return R::Failure(BML_ERROR_TYPE_MISMATCH);
        if (size / width > value.size())
            return R::Failure(BML_ERROR_BUFFER_TOO_SMALL);
        value.resize(size / width);
        return R::Success(std::move(value));
    } else {
        std::conditional_t<std::is_same_v<T, bool>, uint32_t, T> value{};
        size_t size = sizeof value;
        if (int rc = read(&value, size))
            return R::Failure(rc);
        if (size != sizeof value)
            return R::Failure(BML_ERROR_TYPE_MISMATCH);
        return R::Success(static_cast<T>(value));
    }
}

template <class T> Result<T> ReadValue(const Handle &h, Guid type = Type<T>()) {
    if (h.status)
        return Result<T>::Failure(h.status);
    if (!CanRead<T>(type))
        return Result<T>::Failure(BML_ERROR_TYPE_MISMATCH);
    return Read<T>([&](void *p, size_t &size) {
        return h.table->ReadValue(h.ctx, h.id, type, p, &size);
    });
}

inline int Check(const Handle &h) {
    if (h.status)
        return h.status;
    uint32_t valid{};
    if (int rc = h.table->IsValid(h.ctx, h.id, &valid))
        return rc;
    return valid ? BML_OK : BML_ERROR_INVALID_HANDLE;
}

template <class Source, class Fn> struct Observer;
template <class T> struct Extraction;
} // namespace BehaviorDetail

class Task;
template <class T> class TypedTask;

class OutputView {
    bool active;

public:
    explicit OutputView(bool on) : active(on) {}

    bool IsActive() const { return active; }
};

class Outputs {
    friend class Task;
    template <class, class> friend struct BehaviorDetail::Observer;
    template <class> friend struct BehaviorDetail::Extraction;
    friend class BehaviorService;
    using Key = BehaviorDetail::Key;
    BehaviorDetail::Handle handle;

    explicit Outputs(BehaviorDetail::Handle h) : handle(std::move(h)) {}

public:
    Outputs() = default;

    Result<OutputView> Out(Key k) const {
        uint32_t active{};
        int rc = handle.status;
        if (!rc)
            rc = k.Valid() ? handle.table->OutputActive(handle.ctx, handle.id, k.Borrow(), &active)
                           : BML_ERROR_INVALID_PARAMETER;
        return rc ? Result<OutputView>::Failure(rc)
                  : Result<OutputView>::Success(OutputView(active != 0));
    }

    bool IsActive(Key k) const {
        auto out = Out(std::move(k));
        return out && out->IsActive();
    }

    template <class T> Result<T> Get(Key k, Guid type = BehaviorDetail::Type<T>()) const {
        using R = Result<T>;
        if (handle.status)
            return R::Failure(handle.status);
        if (!k.Valid())
            return R::Failure(BML_ERROR_INVALID_PARAMETER);
        if (!BehaviorDetail::CanRead<T>(type))
            return R::Failure(BML_ERROR_TYPE_MISMATCH);
        auto read = [&](void *p, size_t &size) {
            return handle.table->GetOutput(handle.ctx, handle.id, k.Borrow(), type, p, &size);
        };
        return BehaviorDetail::Read<T>(read);
    }
};

namespace BehaviorDetail {
template <class Base, bool Editing> class Draft;
}

class Behavior {
    template <class, bool> friend class BehaviorDetail::Draft;
    using Run = Task;
    friend class BehaviorService;

protected:
    BehaviorDetail::Handle handle;

    const BehaviorDetail::Handle &Data() const { return handle; }

    BehaviorDetail::Handle &Data() { return handle; }

    explicit Behavior(Guid prototype) {
        handle.table = BehaviorDetail::Api();
        handle.status =
            handle.table ? handle.table->CreateBlock(prototype, &handle.id) : BML_ERROR_UNAVAILABLE;
    }

public:
    Behavior() = default;
    Behavior(Behavior &&) noexcept = default;

    Behavior(const Behavior &other) {
        handle.table = other.handle.table;
        handle.status = other.handle.status;
        if (!handle.status)
            handle.status = handle.table->CopyDescription(other.handle.id, &handle.id);
    }

    Behavior &operator=(Behavior &&) noexcept = default;

    Behavior &operator=(const Behavior &other) {
        if (this != &other)
            handle = Behavior(other).handle;
        return *this;
    }
};

template <class T> class TypedBehavior : public Behavior {
    using Run = TypedTask<T>;
    using ResultValue = T;
    friend class BehaviorService;
    std::function<Result<T>(const Outputs &)> extract;

public:
    TypedBehavior(Behavior b, std::function<Result<T>(const Outputs &)> f)
        : Behavior(std::move(b)), extract(std::move(f)) {}
};

namespace BehaviorDetail {
template <class Derived> class Builder : public Behavior {
protected:
    using Behavior::Behavior;

public:
    Derived &Entry(Key k) {
        if (!handle.status)
            handle.status = k.Valid() ? handle.table->SetEntry(handle.id, k.Borrow())
                                      : BML_ERROR_INVALID_PARAMETER;
        return static_cast<Derived &>(*this);
    }

    Derived &OwnerPolicy(BML::OwnerPolicy policy) {
        if (!handle.status)
            handle.status = handle.table->SetPolicy(handle.id, static_cast<uint32_t>(policy));
        return static_cast<Derived &>(*this);
    }

    template <class Fn>
        requires std::invocable<Fn &, const Outputs &>
    auto Returns(Fn fn) const {
        using R = std::invoke_result_t<Fn, const Outputs &>;
        using T = decltype(std::declval<R>().Value());
        return TypedBehavior<T>(*this, std::move(fn));
    }

    template <class T> TypedBehavior<T> Returns(Key key) const {
        return Returns([key = std::move(key)](const Outputs &o) { return o.Get<T>(key); });
    }

    template <class T = void>
        requires std::is_void_v<T>
    TypedBehavior<void> Returns() const {
        return TypedBehavior<void>(*this, [](const Outputs &) { return Result<void>::Success(); });
    }
};

} // namespace BehaviorDetail

class Block : public BehaviorDetail::Builder<Block> {
    using Key = BehaviorDetail::Key;
    using Table = BehaviorDetail::Table;

    template <auto Setter, class T> Block &Assign(Key key, const T &v) {
        if (!handle.status)
            handle.status =
                key.Valid() ? BehaviorDetail::WithValue(v,
                                                        [&](const auto &value) {
                                                            return (handle.table->*Setter)(
                                                                handle.id, key.Borrow(), &value);
                                                        })
                            : BML_ERROR_INVALID_PARAMETER;
        return *this;
    }

public:
    explicit Block(Guid prototype) : Builder(prototype) {}

    template <class T> Block &Pin(Key k, const T &v) {
        return Assign<&Table::SetPin>(std::move(k), v);
    }

    template <class T> Block &Local(Key k, const T &v) {
        return Assign<&Table::SetLocal>(std::move(k), v);
    }

    template <class T> Block &Setting(Key k, const T &v) {
        return Assign<&Table::SetSetting>(std::move(k), v);
    }

    Block &Target(BML_ObjectRef ref) {
        if (!handle.status)
            handle.status = handle.table->SetTarget(handle.id, ref);
        return *this;
    }

    Block &Refresh() {
        if (!handle.status)
            handle.status = handle.table->RefreshBlock(handle.id);
        return *this;
    }
};

enum class Access : uint32_t {
    Private = BML_BEHAVIOR_PRIVATE,
    ReadOnly = BML_BEHAVIOR_READ_ONLY,
    ReadWrite = BML_BEHAVIOR_READ_WRITE
};
enum class FlowMode : uint32_t {
    Normal = BML_BEHAVIOR_NORMAL,
    AllowCycle = BML_BEHAVIOR_ALLOW_CYCLE
};

class Port;
class NodeView;
class LinkView;
class PortView;

namespace BehaviorDetail {
class Symbol {
    friend struct Tokens;

protected:
    Handle handle;

    explicit Symbol(Handle h) : handle(std::move(h)) {}

    const Handle &Data() const { return handle; }

public:
    Symbol() = default;

    bool IsValid() const { return Check(handle) == BML_OK; }

    BML::Error Error() const { return {Check(handle), {}}; }
};

// Neighbour queries pass only a starting element to C. Remember its snapshot
// identity separately so the C++ receiver cannot be ignored.
class SnapshotSymbol : public Symbol {
    friend struct Tokens;
    Id origin{};

protected:
    using Symbol::Symbol;
};

// Only the C interface hands out references. A symbol owns its token, not its target.
struct Tokens {
    static const Handle &Get(const Symbol &s) { return s.handle; }

    template <class T> static Id Source(const T &s) {
        if constexpr (std::derived_from<T, SnapshotSymbol>)
            return s.origin;
        return 0;
    }

    template <class T> static T Wrap(Handle h, Id source = 0) {
        T value(std::move(h));
        if constexpr (std::derived_from<T, SnapshotSymbol>)
            value.origin = source ? source : Get(value).id;
        return value;
    }

    template <class T> static Result<T> Take(Handle h, Id source = 0) {
        if (h.status)
            return Result<T>::Failure(h.status);
        return Result<T>::Success(Wrap<T>(std::move(h), source));
    }
};

template <class T> std::vector<T> Elements(const Handle &h, uint32_t collection, Id source = 0) {
    std::vector<T> result;
    size_t n{};
    if (h.status || h.table->Count(h.ctx, h.id, collection, &n))
        return result;
    result.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        Id id{};
        int rc = h.table->At(h.ctx, h.id, collection, i, &id);
        result.push_back(Tokens::Wrap<T>(Handle(h.table, h.ctx, id, rc), source));
    }
    return result;
}

inline Handle LookupPort(const Handle &h, uint32_t kind, const Key &key) {
    Id id{};
    int rc = h.status;
    if (!rc)
        rc = key.Valid() ? h.table->Port(h.ctx, h.id, kind, key.Borrow(), &id)
                         : BML_ERROR_INVALID_PARAMETER;
    return Handle(h.table, h.ctx, id, rc);
}

template <class Base, class P> class WithPorts : public Base {
    P Lookup(uint32_t kind, const Key &key) const {
        return Tokens::Wrap<P>(LookupPort(this->Data(), kind, key), Tokens::Source(*this));
    }

protected:
    using Base::Base;

public:
    P In(Key k) const { return Lookup(BML_BEHAVIOR_IN, k); }

    P Out(Key k) const { return Lookup(BML_BEHAVIOR_OUT, k); }

    P Pin(Key k) const { return Lookup(BML_BEHAVIOR_PIN, k); }

    P Pout(Key k) const { return Lookup(BML_BEHAVIOR_POUT, k); }

    P Local(Key k) const { return Lookup(BML_BEHAVIOR_LOCAL, k); }

    P Target() const { return Lookup(BML_BEHAVIOR_TARGET, 0); }
};

template <class P, class Base = Symbol> class Edge : public Base {
    using Base::handle;

    struct Endpoints {
        P from, to;
        int32_t delay;
    };

    Endpoints Read() const {
        Id from{}, to{};
        int32_t delay{};
        int rc = handle.status;
        if (!rc)
            rc = handle.table->LinkInfo(handle.ctx, handle.id, &from, &to, &delay);
        return {Tokens::Wrap<P>(Handle(handle.table, handle.ctx, from, rc), Tokens::Source(*this)),
                Tokens::Wrap<P>(Handle(handle.table, handle.ctx, to, rc), Tokens::Source(*this)),
                delay};
    }

protected:
    using Base::Base;

public:
    P From() const { return Read().from; }

    P To() const { return Read().to; }

    int Delay() const { return Read().delay; }
};
} // namespace BehaviorDetail

class Port final : public BehaviorDetail::Symbol {
    using Symbol::Symbol;
};

class Node final : public BehaviorDetail::WithPorts<BehaviorDetail::Symbol, Port> {
    using WithPorts::WithPorts;
};

class Link final : public BehaviorDetail::Edge<Port> {
    using Edge::Edge;
};

namespace BehaviorDetail {
// A Graph accepts only its own symbols. An Edit also accepts the snapshot it was based on.
// These arguments borrow their tokens for one call and preserve failed lookups.
template <class T, class V> struct Operand {
    const Handle &handle;

    Operand(const T &s) : handle(Tokens::Get(s)) {}

    Operand(const V &v) : handle(Tokens::Get(v)) {}
};

template <class Base, bool Editing> class Draft : public WithPorts<Base, BML::Port> {
protected:
    using WithPorts<Base, BML::Port>::WithPorts;
    using WithPorts<Base, BML::Port>::Data;

    using N = std::conditional_t<Editing, Operand<Node, NodeView>, const Node &>;
    using P = std::conditional_t<Editing, Operand<BML::Port, PortView>, const BML::Port &>;
    using L = std::conditional_t<Editing, Operand<Link, LinkView>, const Link &>;

    static const Handle &Arg(const Symbol &s) { return Tokens::Get(s); }

    static const Handle &Arg(const Behavior &s) { return s.handle; }

    template <class T, class V> static const Handle &Arg(Operand<T, V> t) { return t.handle; }

    // A failed structural edit must not silently become a different valid graph.
    template <class... Args> bool Ready(const Args &...args) {
        auto &h = Data();
        if (!h.status)
            for (int rc : {BML_OK, Arg(args).status...})
                if (rc) {
                    h.status = rc;
                    break;
                }
        return !h.status;
    }

    template <class T, class Fn, class... Args> T Make(Fn create, const Args &...args) {
        auto &h = Data();
        Id id{};
        if (Ready(args...))
            h.status = create(h, &id);
        return Tokens::Wrap<T>(Handle(h.table, h.ctx, id, h.status));
    }

    void Wire(auto op, P source, P destination) {
        auto &h = Data();
        if (Ready(source, destination))
            h.status = (h.table->*op)(h.ctx, h.id, Arg(source).id, Arg(destination).id);
    }

protected:
    BML::Port AddGraphPort(std::string_view name, uint32_t kind, Guid type = {}, Id node = 0) {
        return Make<BML::Port>([&](auto &h, Id *id) {
            if (!Detail::IsText(name))
                return BML_ERROR_INVALID_PARAMETER;
            return h.table->AddGraphPort(h.ctx, h.id, node, kind, std::string(name).c_str(), type,
                                    nullptr, id);
        });
    }

    BML::Port Append(N node, std::string_view name, uint32_t kind, Guid type = {})
        requires Editing
    {
        Ready(node);
        return AddGraphPort(name, kind, type, Arg(node).id);
    }

public:
    Node Add(const Behavior &b) {
        return Make<Node>(
            [&](auto &h, Id *id) { return h.table->Add(h.ctx, h.id, b.handle.id, id); }, b);
    }

    BML::Port AddInput(std::string_view name) { return AddGraphPort(name, BML_BEHAVIOR_IN); }

    BML::Port AddOutput(std::string_view name) { return AddGraphPort(name, BML_BEHAVIOR_OUT); }

    BML::Port AddPout(std::string_view name, Guid type) {
        return AddGraphPort(name, BML_BEHAVIOR_POUT, type);
    }

    template <class T> BML::Port AddPin(std::string_view name, const T &value) {
        return Make<BML::Port>([&](auto &h, Id *id) {
            if (!Detail::IsText(name))
                return BML_ERROR_INVALID_PARAMETER;
            return WithValue(value, [&](const auto &v) {
                return h.table->AddGraphPort(h.ctx, h.id, 0, BML_BEHAVIOR_PIN, std::string(name).c_str(),
                                        v.Type, &v, id);
            });
        });
    }

    template <class T>
    BML::Port AddLocal(std::string_view name, const T &value, Access access = Access::Private) {
        return Make<BML::Port>([&](auto &h, Id *id) {
            if (!Detail::IsText(name))
                return BML_ERROR_INVALID_PARAMETER;
            return WithValue(value, [&](const auto &v) {
                return h.table->AddLocal(h.ctx, h.id, std::string(name).c_str(), &v,
                                         static_cast<uint32_t>(access), id);
            });
        });
    }

    Link Flow(P from, P to, int delay = 0, FlowMode mode = FlowMode::Normal) {
        return Make<Link>(
            [&](auto &h, Id *id) {
                return h.table->Flow(h.ctx, h.id, Arg(from).id, Arg(to).id, delay,
                                     static_cast<uint32_t>(mode), id);
            },
            from, to);
    }

    void Reconnect(L link, P from, P to, FlowMode mode = FlowMode::Normal) {
        auto &h = Data();
        if (Ready(link, from, to))
            h.status = h.table->Reconnect(h.ctx, h.id, Arg(link).id, Arg(from).id, Arg(to).id,
                                          static_cast<uint32_t>(mode));
    }

    void Insert(L link, N through) {
        auto &h = Data();
        if (Ready(link, through))
            h.status = h.table->Insert(h.ctx, h.id, Arg(link).id, Arg(through).id);
    }

    Node Refresh(N node) {
        return Make<Node>(
            [&](auto &h, Id *id) { return h.table->RefreshNode(h.ctx, h.id, Arg(node).id, id); },
            node);
    }

    template <class T> void Set(P destination, const T &value) {
        auto &h = Data();
        if (Ready(destination))
            h.status = WithValue(value, [&](const auto &v) {
                return h.table->Set(h.ctx, h.id, Arg(destination).id, &v);
            });
    }

    void BindTo(P source, P destination) { Wire(&Table::BindTo, source, destination); }

    void ShareTo(P source, P destination) { Wire(&Table::ShareTo, source, destination); }

    void Push(P source, P storage) { Wire(&Table::Push, source, storage); }

    void Disconnect(P destination) {
        auto &h = Data();
        if (Ready(destination))
            h.status = h.table->Disconnect(h.ctx, h.id, Arg(destination).id);
    }
};
} // namespace BehaviorDetail

class Graph final : public BehaviorDetail::Draft<BehaviorDetail::Builder<Graph>, false> {
public:
    explicit Graph(std::string_view name) {
        handle.table = BehaviorDetail::Api();
        if (!handle.table)
            handle.status = BML_ERROR_UNAVAILABLE;
        else if (!Detail::IsText(name))
            handle.status = BML_ERROR_INVALID_PARAMETER;
        else
            handle.status = handle.table->CreateGraph(std::string(name).c_str(), &handle.id);
    }

    std::vector<Node> Nodes() const {
        return BehaviorDetail::Elements<Node>(handle, BML_BEHAVIOR_NODES);
    }

    std::vector<Link> Links() const {
        return BehaviorDetail::Elements<Link>(handle, BML_BEHAVIOR_LINKS);
    }
};
} // namespace BML
