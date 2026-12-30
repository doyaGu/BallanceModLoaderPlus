#pragma once

#include <BML/BehaviorDescription.hpp>
#include <BML/BB/Text.h>
#include <initializer_list>
#include <span>

namespace BML {
enum class View : uint32_t { Logical = BML_BEHAVIOR_LOGICAL, Physical = BML_BEHAVIOR_PHYSICAL };
enum class Activation : uint32_t {
    Default = BML_BEHAVIOR_DEFAULT,
    InputOnly = BML_BEHAVIOR_INPUT_ONLY,
    WithParent = BML_BEHAVIOR_WITH_PARENT
};

namespace BehaviorDetail {
inline bool Active(const Handle &h) {
    uint32_t value{};
    return !h.status && !h.table->IsActive(h.ctx, h.id, &value) && value;
}

template <class T> Result<void> Write(const Handle &h, const T &value) {
    if (h.status)
        return Result<void>::Failure(h.status);
    return Detail::ToResult(
        WithValue(value, [&](const auto &v) { return h.table->WriteValue(h.ctx, h.id, &v); }));
}

inline Result<void> Activate(const Handle &h, const Key &k, Activation mode) {
    int rc = h.status;
    if (!rc)
        rc = k.Valid() ? h.table->Activate(h.ctx, h.id, k.Borrow(), static_cast<uint32_t>(mode))
                       : BML_ERROR_INVALID_PARAMETER;
    return Detail::ToResult(rc);
}

inline std::string Name(const Handle &h) {
    size_t n{};
    if (h.status || h.table->ReadName(h.ctx, h.id, nullptr, &n) || !n)
        return {};
    std::string name(n, '\0');
    if (h.table->ReadName(h.ctx, h.id, name.data(), &n) || !n || n > name.size())
        return {};
    name.resize(n - 1);
    return name;
}

template <class... A> Handle Child(const Handle &h, auto op, A... args) {
    Id id{};
    int rc = h.status;
    if (!rc)
        rc = (h.table->*op)(h.ctx, h.id, args..., &id);
    return Handle(h.table, h.ctx, id, rc);
}

// Edits share both the host draft and the first authoring error across copies.
class EditState {
    std::shared_ptr<Handle> draft;

protected:
    explicit EditState(Handle h) : draft(std::make_shared<Handle>(std::move(h))) {}

    Handle &Data() { return *draft; }

    const Handle &Data() const { return *draft; }
};
} // namespace BehaviorDetail

class PortRef;

namespace BehaviorDetail {
template <class Base> class DataPort : public Base {
    using Base::Base;
    PortRef Related(uint32_t relation, uint32_t index) const;

public:
    PortRef DirectSource() const;
    PortRef RealSource() const;
    PortRef Destination(uint32_t index = 0) const;
};
} // namespace BehaviorDetail

class PortRef final : public BehaviorDetail::DataPort<BehaviorDetail::Symbol> {
    using DataPort::DataPort;

public:
    bool IsActive() const { return BehaviorDetail::Active(handle); }

    template <class T> Result<T> Get(Guid type = BehaviorDetail::Type<T>()) const {
        return BehaviorDetail::ReadValue<T>(handle, type);
    }

    template <class T> Result<void> Set(const T &value) const {
        return BehaviorDetail::Write(handle, value);
    }
};

namespace BehaviorDetail {
template <class Base> PortRef DataPort<Base>::Related(uint32_t relation, uint32_t index) const {
    return Tokens::Wrap<PortRef>(Child(this->handle, &Table::DataSource, relation, index));
}

template <class Base> PortRef DataPort<Base>::DirectSource() const {
    return Related(BML_BEHAVIOR_DIRECT_SOURCE, 0);
}

template <class Base> PortRef DataPort<Base>::RealSource() const {
    return Related(BML_BEHAVIOR_REAL_SOURCE, 0);
}

template <class Base> PortRef DataPort<Base>::Destination(uint32_t index) const {
    return Related(BML_BEHAVIOR_DESTINATION, index);
}
} // namespace BehaviorDetail

class NodeRef final : public BehaviorDetail::WithPorts<BehaviorDetail::Symbol, PortRef> {
    using WithPorts::WithPorts;

public:
    bool IsActive() const { return BehaviorDetail::Active(handle); }

    Result<void> Activate(BehaviorDetail::Key input = 0,
                          Activation mode = Activation::Default) const {
        return BehaviorDetail::Activate(handle, input, mode);
    }

    Result<void> ActivateSceneReset() const {
        return Detail::ToResult(handle.status
                                    ? handle.status
                                    : handle.table->ActivateSceneReset(handle.ctx, handle.id));
    }
};

class GraphSnapshot;

class PortView final : public BehaviorDetail::DataPort<BehaviorDetail::SnapshotSymbol> {
    using DataPort::DataPort;

public:
    Result<PortRef> Ref() const {
        return BehaviorDetail::Tokens::Take<PortRef>(
            BehaviorDetail::Child(handle, &BehaviorDetail::Table::Ref));
    }
};

class NodeView final : public BehaviorDetail::WithPorts<BehaviorDetail::SnapshotSymbol, PortView> {
    using WithPorts::WithPorts;

public:
    Result<NodeRef> Ref() const {
        return BehaviorDetail::Tokens::Take<NodeRef>(
            BehaviorDetail::Child(handle, &BehaviorDetail::Table::Ref));
    }

    std::string Name() const { return BehaviorDetail::Name(handle); }

    Result<GraphSnapshot> Inspect() const;
};

class LinkView final : public BehaviorDetail::Edge<PortView, BehaviorDetail::SnapshotSymbol> {
    using Edge::Edge;
};

struct Text2DOptions {
    std::string Text;
    int32_t FontIndex = 0, Alignment = 0, Flags = 1;
    BML_Rect Margin{2, 2, 2, 2};
    BML_Vec2 Offset{}, ParagraphIndentation{};
    BML_ObjectRef BackgroundMaterial{}, CaretMaterial{};
    float CaretSize = 0.1f;
};

class HookContext {
    friend class Edit;
    BehaviorDetail::Handle frame;
    using Table = BehaviorDetail::Table;

    HookContext(const Table *api, BML_ModContextHandle ctx, BehaviorDetail::Id id)
        : frame(BehaviorDetail::Handle::Borrow(api, ctx, id)) {}

public:
    HookContext(const HookContext &) = delete;
    HookContext &operator=(const HookContext &) = delete;

    float DeltaTime() const {
        float value{};
        frame.table->HookDeltaTime(frame.ctx, frame.id, &value);
        return value;
    }

    NodeRef Node() const {
        return BehaviorDetail::Tokens::Wrap<NodeRef>(
            BehaviorDetail::Child(frame, &Table::HookNode));
    }

    bool IsInputActive(uint32_t index) const {
        uint32_t active{};
        return !frame.table->HookInputActive(frame.ctx, frame.id, index, &active) && active;
    }

    bool IsSkipped() const {
        uint32_t skipped{};
        return !frame.table->HookIsSkipped(frame.ctx, frame.id, &skipped) && skipped;
    }

    Result<void> Skip() { return Detail::ToResult(frame.table->Skip(frame.ctx, frame.id)); }

    Result<void> ActivateOutput(uint32_t index) {
        return Detail::ToResult(frame.table->ActivateOutput(frame.ctx, frame.id, index));
    }

    Result<void> ActivateAllOutputs() {
        return Detail::ToResult(frame.table->ActivateAllOutputs(frame.ctx, frame.id));
    }
};

class Edit final : public BehaviorDetail::Draft<BehaviorDetail::EditState, true> {
    friend struct GraphRuntime;
    friend class GraphSnapshot;
    friend class BehaviorService;
    friend class Patch;

    explicit Edit(BehaviorDetail::Handle h) : Draft(std::move(h)) {}

    using Id = BehaviorDetail::Id;

    template <class Fn>
    static int Apply(BML_ModContextHandle ctx, std::span<const Edit> edits, Fn apply) {
        if (!edits.size())
            return BML_ERROR_INVALID_PARAMETER;
        std::vector<Id> ids;
        ids.reserve(edits.size());
        for (const auto &edit : edits) {
            const auto &h = edit.Data();
            if (h.status)
                return h.status;
            if (h.ctx != ctx)
                return BML_ERROR_INVALID_HANDLE;
            ids.push_back(h.id);
        }
        return apply(ids.data(), ids.size());
    }

    using Table = BehaviorDetail::Table;

    template <class F, class Register> int RegisterHook(F &&fn, Register install) noexcept {
        return Detail::Guard([&]() -> int {
            struct Closure {
                const Table *table;
                std::decay_t<F> fn;

                static int BML_CDECL Invoke(void *user, BML_ModContextHandle ctx, Id id) noexcept {
                    auto &c = *static_cast<Closure *>(user);
                    return Detail::Guard([&]() -> int {
                        HookContext frame(c.table, ctx, id);
                        std::invoke(c.fn, frame);
                        return BML_OK;
                    });
                }

                static void BML_CDECL Release(void *user) noexcept {
                    delete static_cast<Closure *>(user);
                }
            };

            auto owner = std::make_unique<Closure>(Closure{Data().table, std::forward<F>(fn)});
            BML_BehaviorHook hook{sizeof hook, Closure::Invoke, owner.get(), Closure::Release};
            int rc = install(&hook);
            if (!rc)
                owner.release();
            return rc;
        });
    }

    template <class F> void Attach(auto op, auto anchor, F &&fn) {
        if (!Ready(anchor))
            return;
        auto &h = Data();
        h.status = RegisterHook(std::forward<F>(fn), [&](auto *hook) {
            return (h.table->*op)(h.ctx, h.id, Arg(anchor).id, hook);
        });
    }

public:
    template <class F> void Hook(L edge, F &&fn) {
        Attach(&Table::Hook, edge, std::forward<F>(fn));
    }

    template <class F> void HookBefore(N node, F &&fn) {
        Attach(&Table::HookBefore, node, std::forward<F>(fn));
    }

    template <class F> void HookAfter(N node, F &&fn) {
        Attach(&Table::HookAfter, node, std::forward<F>(fn));
    }

    template <class F> void Tap(P port, F &&fn) { Attach(&Table::Tap, port, std::forward<F>(fn)); }

    template <class F>
    Node CreateHook(std::string_view name, uint32_t inputs, uint32_t outputs, F &&fn) {
        return Make<Node>([&](auto &h, Id *id) {
            if (!Detail::IsText(name))
                return BML_ERROR_INVALID_PARAMETER;
            return RegisterHook(std::forward<F>(fn), [&](auto *hook) {
                return h.table->CreateHook(h.ctx, h.id, std::string(name).c_str(), inputs, outputs,
                                           hook, id);
            });
        });
    }

    Node CreateText2D(BML_ObjectRef target, std::string_view text) {
        Text2DOptions o;
        o.Text = text;
        return CreateText2D(target, o);
    }

    Node CreateText2D(BML_ObjectRef target, const Text2DOptions &o) {
        return Make<Node>([&](auto &h, Id *id) {
            if (!Detail::IsText(o.Text))
                return BML_ERROR_INVALID_PARAMETER;
            BML_BBText2DOptions options{sizeof options,
                                        o.Text.c_str(),
                                        o.FontIndex,
                                        o.Alignment,
                                        o.Flags,
                                        o.Margin,
                                        o.Offset,
                                        o.ParagraphIndentation,
                                        o.BackgroundMaterial,
                                        o.CaretMaterial,
                                        o.CaretSize};
            return BML_CreateText2DEx(h.table, h.ctx, h.id, target, &options, id);
        });
    }

    Edit(const Edit &) = default;
    Edit &operator=(const Edit &) = default;

    Port AppendIn(N node, std::string_view name) { return Append(node, name, BML_BEHAVIOR_IN); }

    Port AppendOut(N node, std::string_view name) { return Append(node, name, BML_BEHAVIOR_OUT); }

    Port AppendPin(N node, std::string_view name, Guid type) {
        return Append(node, name, BML_BEHAVIOR_PIN, type);
    }

    Port AppendPout(N node, std::string_view name, Guid type) {
        return Append(node, name, BML_BEHAVIOR_POUT, type);
    }
};

class GraphSnapshot final
    : public BehaviorDetail::WithPorts<BehaviorDetail::SnapshotSymbol, PortView> {
    using WithPorts::WithPorts;
    using Table = BehaviorDetail::Table;
    using Tokens = BehaviorDetail::Tokens;
    using H = BehaviorDetail::Handle;
    using S = std::string_view;

    struct From {
        const BehaviorDetail::SnapshotSymbol &item;

        From(const NodeView &node) : item(node) {}

        From(const PortView &port) : item(port) {}
    };

    H Find(auto op, S name, const std::optional<Guid> &type) const {
        if (!Detail::IsText(name))
            return H(nullptr, 0, 0, BML_ERROR_INVALID_PARAMETER);
        return BehaviorDetail::Child(handle, op, std::string(name).c_str(),
                                     type ? &*type : nullptr);
    }

    template <class T> Result<T> Follow(From from, auto op, auto... args) const {
        const auto &h = Tokens::Get(from.item);
        if (h.status)
            return Result<T>::Failure(h.status);
        if (handle.status || Tokens::Source(from.item) != handle.id)
            return Result<T>::Failure(BML_ERROR_INVALID_HANDLE);
        return Tokens::Take<T>(BehaviorDetail::Child(h, op, args...), handle.id);
    }

    template <class T> Result<T> Neighbor(From from, auto op, S filter) const {
        if (!Detail::IsText(filter))
            return Result<T>::Failure(BML_ERROR_INVALID_PARAMETER);
        return Follow<T>(from, op, filter.empty() ? nullptr : std::string(filter).c_str());
    }

public:
    std::string Name() const { return BehaviorDetail::Name(handle); }

    Result<NodeRef> Ref() const {
        return Tokens::Take<NodeRef>(BehaviorDetail::Child(handle, &Table::Ref));
    }

    std::vector<NodeView> Nodes() const {
        return BehaviorDetail::Elements<NodeView>(handle, BML_BEHAVIOR_NODES, handle.id);
    }

    std::vector<LinkView> Links() const {
        return BehaviorDetail::Elements<LinkView>(handle, BML_BEHAVIOR_LINKS, handle.id);
    }

    Result<NodeView> FindFirst(S name, std::optional<Guid> prototype = {}) const {
        return Tokens::Take<NodeView>(Find(&Table::FindFirst, name, prototype), handle.id);
    }

    Result<NodeView> FindUnique(S name, std::optional<Guid> prototype = {}) const {
        return Tokens::Take<NodeView>(Find(&Table::FindUnique, name, prototype), handle.id);
    }

    std::vector<NodeView> FindAll(S name, std::optional<Guid> prototype = {}) const {
        return BehaviorDetail::Elements<NodeView>(Find(&Table::FindAll, name, prototype),
                                                  BML_BEHAVIOR_NODES, handle.id);
    }

    Result<NodeView> Next(From from, S filter = {}) const {
        return Neighbor<NodeView>(from, &Table::Next, filter);
    }

    Result<NodeView> Previous(From from, S filter = {}) const {
        return Neighbor<NodeView>(from, &Table::Previous, filter);
    }

    Result<LinkView> NextLink(From from, S filter = {}) const {
        return Neighbor<LinkView>(from, &Table::NextLink, filter);
    }

    Result<LinkView> PreviousLink(From from, S filter = {}) const {
        return Neighbor<LinkView>(from, &Table::PreviousLink, filter);
    }

    Result<NodeView> FindEndOfChain(From from) const {
        return Follow<NodeView>(from, &Table::FindEndOfChain);
    }

    BML::Edit Edit() const { return BML::Edit(BehaviorDetail::Child(handle, &Table::BeginEdit)); }
};

inline Result<GraphSnapshot> NodeView::Inspect() const {
    return BehaviorDetail::Tokens::Take<GraphSnapshot>(
        BehaviorDetail::Child(handle, &BehaviorDetail::Table::InspectChild));
}

class Script final {
    friend class BehaviorService;
    BehaviorDetail::Handle handle;

    explicit Script(BehaviorDetail::Handle h) : handle(std::move(h)) {}

    Result<void> Control(auto op) {
        return Detail::ToResult(handle.status ? handle.status
                                              : (handle.table->*op)(handle.ctx, handle.id));
    }

public:
    Script() = default;
    Script(Script &&) noexcept = default;
    Script &operator=(Script &&) noexcept = default;

    bool IsValid() const { return BehaviorDetail::Check(handle) == BML_OK; }

    Result<void> Activate() { return Control(&BehaviorDetail::Table::ActivateScript); }

    Result<void> Deactivate() { return Control(&BehaviorDetail::Table::DeactivateScript); }

    Result<void> Restart() { return Control(&BehaviorDetail::Table::RestartScript); }

    Result<GraphSnapshot> Inspect(View view = View::Logical) const {
        return BehaviorDetail::Tokens::Take<GraphSnapshot>(BehaviorDetail::Child(
            handle, &BehaviorDetail::Table::InspectScript, static_cast<uint32_t>(view)));
    }

    Result<void> Close() {
        return handle.id ? Control(&BehaviorDetail::Table::CloseScript) : Result<void>::Success();
    }
};

class Patch final {
    friend class BehaviorService;
    BehaviorDetail::Handle handle;

    explicit Patch(BehaviorDetail::Handle h) : handle(std::move(h)) {}

    template <class T> Result<T> Reference(const BehaviorDetail::Symbol &s) const {
        const auto &symbol = BehaviorDetail::Tokens::Get(s);
        if (symbol.status)
            return Result<T>::Failure(symbol.status);
        if (symbol.ctx != handle.ctx)
            return Result<T>::Failure(BML_ERROR_INVALID_HANDLE);
        return BehaviorDetail::Tokens::Take<T>(
            BehaviorDetail::Child(handle, &BehaviorDetail::Table::Resolve, symbol.id));
    }

public:
    Patch() = default;
    Patch(Patch &&) noexcept = default;
    Patch &operator=(Patch &&) noexcept = default;
    // Releasing the exclusive token requests close, including on move assignment.
    ~Patch() = default;

    bool IsValid() const { return BehaviorDetail::Check(handle) == BML_OK; }

    Result<void> SetEnabled(bool enabled) {
        return Detail::ToResult(handle.status
                                    ? handle.status
                                    : handle.table->SetEnabled(handle.ctx, handle.id, enabled));
    }

    Result<void> Replace(Edit &edit) { return Replace({edit}); }

    Result<void> Replace(std::initializer_list<Edit> edits) {
        return Replace(std::span<const Edit>(edits));
    }

    Result<void> Replace(std::span<const Edit> edits) {
        if (handle.status)
            return Result<void>::Failure(handle.status);
        return Detail::ToResult(Edit::Apply(handle.ctx, edits, [&](auto ids, size_t count) {
            return handle.table->Replace(handle.ctx, handle.id, ids, count);
        }));
    }

    Result<NodeRef> Resolve(const Node &node) const { return Reference<NodeRef>(node); }

    Result<PortRef> Resolve(const Port &port) const { return Reference<PortRef>(port); }

    Result<void> Close() {
        if (!handle.id)
            return Result<void>::Success();
        return Detail::ToResult(handle.table->ClosePatch(handle.ctx, handle.id));
    }
};
} // namespace BML
