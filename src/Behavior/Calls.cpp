#include "Behavior/Calls.h"
#include "Behavior/Scene.h"
#include "Behavior/Detached.h"
#include "Behavior/NamedBlocks.h"
#include "Behavior/LoadFile.h"
#include "BML/ILogger.h"
#include <memory>
#include <set>
#include "BML/Guids/Logics.h"
#include "BML/Guids/Interface.h"
#include "BML/Guids/Narratives.h"
#include "BML/Guids/physics_RT.h"

#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <variant>

namespace BML::BehaviorRuntime {
namespace {
using Id = BML_BehaviorHandle;
using ContextId = BML_ModContextHandle;
using Key = BML_BehaviorKey;
using Guid = BML_BehaviorGuid;
using Request = BML_BehaviorRequest;
using Ref = BML_ObjectRef;
using NamedBlocks::Block;

CKGUID Type(Guid g) {
    return CKGUID(g.Data1, g.Data2);
}

bool Null(Ref r) {
    return !r.Domain && !r.Slot && !r.Generation;
}

std::string Utf8(const char *s) {
    if (!s)
        return {};
    return utils::Utf16ToUtf8(utils::AnsiToUtf16(s));
}

// Only self-contained data crosses the CK execution boundary. In particular a
// CK_ID is never interpreted as a Mod-supplied object reference or vice versa.
size_t FixedSize(CKGUID type, CKContext *ck) {
    if (type == CKPGUID_RECT)
        return sizeof(BML_Rect);
    if (type == CKPGUID_2DVECTOR)
        return sizeof(BML_Vec2);
    if (type == CKPGUID_FONT || type == CKPGUID_ALIGNMENT || type == CKPGUID_TEXTPROPERTIES ||
        type == CKPGUID_PERCENTAGE || type == CKPGUID_ANGLE)
        return 4;
    if (type == CKPGUID_VECTOR)
        return sizeof(BML_Vec3);
    if (type == CKPGUID_OBJECT || type == CKPGUID_3DENTITY)
        return sizeof(Ref);
    if (type == CKPGUID_KEY || type == CKPGUID_ATTRIBUTE || type == CKPGUID_TIME ||
        type == CKPGUID_CLASSID || type == CKPGUID_INT || type == CKPGUID_BOOL ||
        type == CKPGUID_FLOAT)
        return 4;
    if (type == CKGUID(0, 0) || type == CKPGUID_POINTER || type == CKPGUID_OBJECTARRAY)
        return 0;
    // Authoring copies opaque scalar bits without consulting CK. A concrete
    // registry and a scalar declaration are mandatory at the live boundary.
    if (!ck)
        return sizeof(uint32_t);
    auto *pm = ck->GetParameterManager();
    auto *d = pm ? pm->GetParameterTypeDescription(type) : nullptr;
    if (!d || !d->Valid || d->Cid || d->DefaultSize != sizeof(uint32_t) ||
        d->CreateDefaultFunction || d->DeleteFunction || d->CheckFunction ||
        (d->dwFlags & (CKPARAMETERTYPE_VARIABLESIZE | CKPARAMETERTYPE_STRUCT)))
        return 0;
    return d->DerivedFrom == CKPGUID_INT || d->DerivedFrom == CKPGUID_FLOAT ||
                   (d->dwFlags & (CKPARAMETERTYPE_ENUMS | CKPARAMETERTYPE_FLAGS))
               ? sizeof(uint32_t)
               : 0;
}

struct Value {
    CKGUID type{0, 0};
    std::vector<unsigned char> bytes;

    template <class T> T As() const {
        T v{};
        std::memcpy(&v, bytes.data(), sizeof v);
        return v;
    }

    void Save(const void *p, size_t n) {
        bytes.resize(n);
        if (n)
            std::memcpy(bytes.data(), p, n);
    }

    int Assign(const BML_BehaviorValue &v, CKContext *ck = nullptr) {
        if ((!v.Data && v.Size) || v.Size > INT_MAX)
            return BML_ERROR_INVALID_PARAMETER;
        type = Type(v.Type);
        if (type == CKPGUID_STRING || type == CKPGUID_MESSAGE) {
            if (v.Size && (std::memchr(v.Data, 0, v.Size) ||
                           !utils::IsValidUtf8({static_cast<const char *>(v.Data), v.Size})))
                return BML_ERROR_INVALID_PARAMETER;
        } else {
            auto size = FixedSize(type, ck);
            if (!size || size != v.Size)
                return BML_ERROR_TYPE_MISMATCH;
        }
        Save(v.Data, v.Size);
        if (type == CKPGUID_BOOL && As<uint32_t>() > 1)
            return BML_ERROR_INVALID_PARAMETER;
        return BML_OK;
    }

    // Lossless conversions only. Never promote a key, a boolean or an enum
    // simply because its storage happens to be four bytes.
    int Convert(CKGUID to) {
        if (type == to)
            return BML_OK;
        if (type == CKPGUID_INT && to == CKPGUID_FLOAT) {
            const auto n = As<int32_t>();
            float f = static_cast<float>(n);
            if (double(f) != double(n))
                return BML_ERROR_TYPE_MISMATCH;
            Save(&f, sizeof f);
        } else if (type == CKPGUID_FLOAT && to == CKPGUID_INT) {
            const auto f = As<float>();
            if (!std::isfinite(f) || double(f) < INT32_MIN || double(f) > INT32_MAX ||
                std::trunc(f) != f)
                return BML_ERROR_TYPE_MISMATCH;
            const auto n = static_cast<int32_t>(f);
            Save(&n, sizeof n);
        } else
            return BML_ERROR_TYPE_MISMATCH;
        type = to;
        return BML_OK;
    }

    int Read(Guid as, void *dst, size_t *size) const {
        if (!size)
            return BML_ERROR_INVALID_PARAMETER;
        const auto requested = Type(as);
        if (type == CKGUID(0, 0) || requested == CKGUID(0, 0))
            return BML_ERROR_TYPE_MISMATCH;
        // An entity can also be read as a generic ObjectRef, never the reverse.
        if (type != requested && !(type == CKPGUID_3DENTITY && requested == CKPGUID_OBJECT)) {
            auto copy = *this;
            if (int rc = copy.Convert(requested))
                return rc;
            return copy.Read(as, dst, size);
        }
        size_t capacity = dst ? *size : 0;
        *size = bytes.size();
        if (!dst)
            return BML_OK;
        if (capacity < bytes.size())
            return BML_ERROR_BUFFER_TOO_SMALL;
        if (!bytes.empty())
            std::memcpy(dst, bytes.data(), bytes.size());
        return BML_OK;
    }
};

struct Selector {
    uint32_t index{};
    std::optional<std::string> name;
    Selector() = default;

    explicit Selector(Key k) : index(k.Index) {
        if (k.Name)
            name = k.Name;
    }

    template <class F> int Find(size_t count, F get, size_t &pos) const {
        if (!name) {
            pos = index;
            return pos < count ? BML_OK : BML_ERROR_NOT_FOUND;
        }
        if (!utils::IsValidUtf8(*name))
            return BML_ERROR_INVALID_PARAMETER;
        bool found = false;
        for (size_t i = 0; i < count; ++i) {
            if (*name != get(i))
                continue;
            if (found)
                return BML_ERROR_AMBIGUOUS;
            pos = i;
            found = true;
        }
        return found ? BML_OK : BML_ERROR_NOT_FOUND;
    }
};

enum class Kind { Setting, Pin, Local, Refresh };

struct Assignment {
    Kind kind;
    Selector key;
    Value value;
};

struct GraphData;

struct Description {
    std::shared_ptr<GraphData> graph;
    CKGUID prototype{0, 0};
    uint32_t policy = BML_BEHAVIOR_OWNER_OPTIONAL;
    std::optional<Ref> target;
    Selector entry;
    std::vector<Assignment> assignments;
};

// Node zero denotes the graph boundary. Numeric symbols are local to one
// description, never CK object IDs. The runtime resolves names after Settings.
struct Address {
    size_t node{};
    uint32_t kind{};
    Selector key;

    bool operator==(const Address &b) const {
        return node == b.node && kind == b.kind && key.name == b.key.name &&
               (key.name || key.index == b.key.index);
    }
};

struct Edge {
    Address from, to;
    int delay{};
    bool redirected{};
    bool operator==(const Edge &) const = default;
};
enum class Connection { Bind, Share, Push, Set, Disconnect };

constexpr bool NeedsSource(Connection op) {
    return op != Connection::Set && op != Connection::Disconnect;
}

struct Wiring {
    Connection op;
    Address from, to;
    Value literal;
};

struct Declaration {
    std::string name;
    Value initial;
    uint32_t access{};
};

enum class Role { Root, Node, Port, Link, List };

// Structural samples never retain engine pointers. Slot reuse must not turn
// an old snapshot or live reference into authority over a different object.
struct Object : Ref {
    Object(CKObject *o = nullptr) : Ref(o ? BML_GetModContext()->ObjectRefs().Issue(o) : Ref{}) {}

    template <class T = CKObject> T *Get() const {
        return static_cast<T *>(BML_GetModContext()->ObjectRefs().Resolve(*this));
    }

    bool operator==(const Object &r) const {
        return Domain == r.Domain && Slot == r.Slot && Generation == r.Generation;
    }
};

struct Socket {
    Object object;
    std::string name;
    CKGUID type{0, 0};
    std::vector<Object> sources;
    bool operator==(const Socket &) const = default;
};

struct Layout {
    Object node, parent, owner;
    std::string name;
    CKGUID prototype;
    uint64_t revision;
    std::vector<Socket> ports[6];
    bool operator==(const Layout &) const = default;
};

struct Picture {
    uint32_t view;
    std::vector<Layout> nodes;
    std::vector<Object> identities;
    std::vector<Edge> links;
    bool operator==(const Picture &) const = default;
};

struct View {
    std::shared_ptr<const Picture> image;
    Role role = Role::Root;
    Address address{};
    std::vector<size_t> matches;
};

struct Installation {
    // Only a pin still pointing at its original literal is writable.
    std::vector<std::pair<Object, Object>> literals;

    bool Owns(CKObject *slot, CKObject *source) const {
        for (auto &[pin, value] : literals)
            if (pin.Get() == slot && value.Get() == source)
                return true;
        return false;
    }
};

struct Live {
    Layout layout;
    uint32_t kind = UINT32_MAX;
    int index{};
    Object storage;
    uint32_t relation{}, destination{};
    std::weak_ptr<Installation> installation;
    bool managed = false;
};
struct Batch;
using PatchData = std::shared_ptr<Batch>;

struct Appended {
    Address port;
    std::string name;
    CKGUID type;
};

void ReleaseCallback(BML_ReleaseFn release, void *data) noexcept;

struct HookAction {
    BML_BehaviorHook callback{};
    bool failed = false;

    ~HookAction() { ReleaseCallback(callback.Release, callback.UserData); }
};

struct HookBinding {
    enum class Kind { Edge, Tap, Custom, Before, After };
    Kind kind;
    Address address;
    std::string name;
    uint32_t inputs, outputs;
    std::shared_ptr<HookAction> action;
};

struct HookFrame {
    GraphDetail::Execution *call;
    std::weak_ptr<Installation> installation;
};

struct ScriptToken {};

struct GraphData {
    std::function<int(uint64_t)> extend;
    std::shared_ptr<const Picture> base;
    bool sealed = false;
    std::vector<Appended> appended;
    std::vector<HookBinding> hooks;
    std::string name;
    std::vector<Declaration> ports[5];
    std::vector<Description> nodes;
    std::vector<uint64_t> revisions;
    std::vector<Edge> links;
    std::vector<Wiring> wiring, instructions;
};

struct Symbol {
    Id graph;
    Role role;
    Address address;
    uint64_t revision{};
    std::weak_ptr<GraphData> edit;
};

struct Snapshot {
    std::vector<std::pair<std::string, bool>> signals;
    std::vector<std::pair<std::string, Value>> values;
    std::optional<Value> extracted;
};

// Handle identities are never recycled. Keep the registry lock out of CK,
// observer code and user extractors, all of which can reenter the service.
struct TaskData {
    uint32_t state = BML_BEHAVIOR_RUNNING;
    int error = BML_ERROR_NOT_READY;
    Snapshot result;
};

using Task = std::shared_ptr<TaskData>;

// A live endpoint identifies its original instance, never an engine pointer.
// Only the root entry (instance == 0) owns the execution.
struct Endpoint {
    Id instance = 0;
    uint32_t kind = UINT32_MAX;
    int index = 0;

    bool IsPort() const { return kind != UINT32_MAX; }
};

struct Signal {
    bool active;
};

using Item = std::variant<Description, Snapshot, Value, Task, Endpoint, Signal, Symbol, View, Live,
                          PatchData, HookFrame, ScriptToken>;

struct Record {
    ContextId owner;
    Item data;
    size_t refs = 1;
};

std::mutex mutex;
Id sequence = 0;
std::map<Id, Record> items;

int StoreLocked(ContextId ctx, Item data, Id *id) {
    if (sequence == UINT64_MAX)
        return BML_ERROR_OUT_OF_MEMORY;
    const Id fresh = ++sequence;
    items.emplace(fresh, Record{ctx, std::move(data)});
    *id = fresh;
    return BML_OK;
}

int Store(ContextId ctx, Item data, Id *id) {
    std::lock_guard lock(mutex);
    return StoreLocked(ctx, std::move(data), id);
}

int ReadCollection(ContextId, Id, uint32_t, size_t *, size_t, Id *);
int ViewLink(ContextId, Id, Id *, Id *, int32_t *);
unsigned executionDepth = 0;

struct Mutation {
    Mutation() { ++executionDepth; }

    ~Mutation() { --executionDepth; }
};

bool EditingLocked() noexcept {
    return GraphRuntime::Editing() || (executionDepth && !GraphDetail::Loading());
}

int SceneAccess(ContextId ctx) {
    if (ctx && BML_GetModContext() && BML_GetModContext()->IsMainThread() &&
        executionDepth && !GraphDetail::Loading())
        return BML_ERROR_BUSY;
    return ctx ? NamedBlocks::Run(
                     ctx, [](ModContext &, bool) { return BML_OK; }, Runtime::Access::Inspect)
               : BML_OK;
}

#include "GraphDraft.inl"

template <class T, class F> int Visit(ContextId ctx, Id id, F fn) {
    return Runtime::Guard([&]() -> int {
        std::lock_guard lock(mutex);
        auto it = items.find(id);
        if (it == items.end() || it->second.owner != ctx)
            return BML_ERROR_INVALID_HANDLE;
        auto *value = std::get_if<T>(&it->second.data);
        return value ? fn(*value) : BML_ERROR_INVALID_HANDLE;
    });
}

int BML_CDECL CreateBlock(Guid g, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    if (!g.Data1 && !g.Data2)
        return BML_ERROR_INVALID_PARAMETER;
    return Runtime::Guard([&] {
        Description d;
        d.prototype = Type(g);
        return Store(0, std::move(d), out);
    });
}

int BML_CDECL CopyDescription(Id id, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    Description d;
    if (int rc = Visit<Description>(0, id, [&](const auto &src) {
            d = src;
            return BML_OK;
        }))
        return rc;
    return Runtime::Guard([&] { return Store(0, std::move(d), out); });
}

int BML_CDECL SetPolicy(Id id, uint32_t policy) {
    if (policy > BML_BEHAVIOR_OWNER_REQUIRED)
        return BML_ERROR_INVALID_PARAMETER;
    return Visit<Description>(0, id, [&](auto &d) {
        d.policy = policy;
        return BML_OK;
    });
}

int BML_CDECL SetEntry(Id id, Key k) {
    return Visit<Description>(0, id, [&](auto &d) {
        d.entry = Selector(k);
        return BML_OK;
    });
}

int BML_CDECL SetTarget(Id id, Ref ref) {
    return Visit<Description>(0, id, [&](auto &d) {
        if (d.graph)
            return BML_ERROR_INVALID_HANDLE;
        d.target = ref;
        return BML_OK;
    });
}

template <Kind K> int BML_CDECL Assign(Id id, Key key, const BML_BehaviorValue *v) {
    if (!v)
        return BML_ERROR_INVALID_PARAMETER;
    return Visit<Description>(0, id, [&](Description &d) {
        if (d.graph)
            return BML_ERROR_INVALID_HANDLE;
        Assignment a{K, Selector(key), {}};
        if (int rc = a.value.Assign(*v))
            return rc;
        d.assignments.push_back(std::move(a));
        return BML_OK;
    });
}

int BML_CDECL Refresh(Id id) {
    return Visit<Description>(0, id, [](Description &d) {
        if (d.graph)
            return BML_ERROR_INVALID_HANDLE;
        d.assignments.push_back({Kind::Refresh, {}, {}});
        return BML_OK;
    });
}

void CloseLastOwner(Id id);
void ReleasePatch(Id id);
int ReleaseScript(Id id);
bool Current(const Live &ref);
bool OpenPatch(Id id);
bool StillLive(ContextId ctx, Id id);

int Drop(ContextId ctx, Id id, bool borrowed = false) {
    bool close = false, patch = false, script = false;
    // Dropping an uncommitted edit may call a Mod release function.
    decltype(items)::node_type retired;
    {
        std::lock_guard lock(mutex);
        auto it = items.find(id);
        if (it == items.end() || it->second.owner != ctx)
            return BML_ERROR_INVALID_HANDLE;
        if (!borrowed && std::holds_alternative<HookFrame>(it->second.data))
            return BML_ERROR_INVALID_HANDLE;
        if (!--it->second.refs) {
            auto *endpoint = std::get_if<Endpoint>(&it->second.data);
            close = endpoint && !endpoint->instance;
            patch = std::holds_alternative<PatchData>(it->second.data);
            script = std::holds_alternative<ScriptToken>(it->second.data);
            retired = items.extract(it);
        }
    }
    if (script)
        ReleaseScript(id);
    if (patch)
        ReleasePatch(id);
    if (close)
        CloseLastOwner(id);
    return BML_OK;
}

struct Borrow {
    ContextId ctx;
    Id id;

    ~Borrow() {
        if (id)
            Drop(ctx, id, true);
    }
};

template <class F> int Access(ContextId ctx, F fn, Runtime::Access op = Runtime::Access::Inspect) {
    if (!ctx)
        return Runtime::Guard(fn);
    return NamedBlocks::Run(ctx, [&](ModContext &, bool) { return fn(); }, op);
}

int BML_CDECL Release(ContextId ctx, Id id) {
    return Access(ctx, [&] { return Drop(ctx, id); }, Runtime::Access::Release);
}

int BML_CDECL Retain(ContextId ctx, Id id) {
    return Access(ctx, [&] {
        if (ctx && !StillLive(ctx, id))
            return BML_ERROR_INVALID_HANDLE;
        std::lock_guard lock(mutex);
        auto it = items.find(id);
        if (it == items.end() || it->second.owner != ctx)
            return BML_ERROR_INVALID_HANDLE;
        if (std::holds_alternative<HookFrame>(it->second.data) ||
            std::holds_alternative<PatchData>(it->second.data) ||
            std::holds_alternative<ScriptToken>(it->second.data))
            return BML_ERROR_INVALID_HANDLE;
        if (!ctx && !LiveSymbol(id))
            return BML_ERROR_INVALID_HANDLE;
        if (it->second.refs == SIZE_MAX)
            return BML_ERROR_OUT_OF_MEMORY;
        ++it->second.refs;
        return BML_OK;
    });
}

int BML_CDECL IsValid(ContextId ctx, Id id, uint32_t *valid) {
    if (!valid)
        return BML_ERROR_INVALID_PARAMETER;
    *valid = 0;
    return Access(ctx, [&] {
        *valid = StillLive(ctx, id);
        return BML_OK;
    });
}

int BML_CDECL GetOutput(ContextId ctx, Id id, Key key, Guid type, void *out, size_t *bytes) {
    return Access(ctx, [&] {
        return Visit<Snapshot>(ctx, id, [&](const Snapshot &s) {
            size_t pos{};
            if (int rc = Selector(key).Find(
                    s.values.size(), [&](size_t i) -> const auto & { return s.values[i].first; },
                    pos))
                return rc;
            return s.values[pos].second.Read(type, out, bytes);
        });
    });
}

int BML_CDECL OutputActive(ContextId ctx, Id id, Key key, uint32_t *active) {
    if (!active)
        return BML_ERROR_INVALID_PARAMETER;
    *active = 0;
    return Access(ctx, [&] {
        return Visit<Snapshot>(ctx, id, [&](const Snapshot &s) {
            size_t pos{};
            if (int rc = Selector(key).Find(
                    s.signals.size(), [&](size_t i) -> const auto & { return s.signals[i].first; },
                    pos))
                return rc;
            *active = s.signals[pos].second;
            return BML_OK;
        });
    });
}

CKBeObject *Resolve(ModContext &host, Ref ref) {
    auto *obj = host.ObjectRefs().Resolve(ref);
    return NamedBlocks::Live(host.GetCKContext(), obj, CKCID_BEOBJECT)
               ? static_cast<CKBeObject *>(obj)
               : nullptr;
}

template <class F> int Locate(const Selector &key, int count, F get, int &at) {
    size_t i{};
    int rc = key.Find(
        count,
        [&](size_t j) {
            auto *o = get(static_cast<int>(j));
            return o ? Utf8(o->GetName()) : std::string{};
        },
        i);
    if (!rc)
        at = static_cast<int>(i);
    return rc;
}

using ObjectInputs = std::map<CKParameter *, Ref>;

// The public representation of a message is its UTF-8 name. CK stores
// a registered message ID, even when the name happens to be four bytes.
int NativeValue(CKContext *ck, Value &value) {
    if (value.type == CKPGUID_CLASSID) {
        auto id = value.As<int32_t>();
        if (id < 0 || id >= CKGetClassCount() || !CKGetClassDesc(id))
            return BML_ERROR_INVALID_PARAMETER;
    }
    if (value.type != CKPGUID_STRING && value.type != CKPGUID_MESSAGE)
        return FixedSize(value.type, ck) == value.bytes.size() ? BML_OK : BML_ERROR_TYPE_MISMATCH;
    std::string text(value.bytes.begin(), value.bytes.end());
    auto native = NamedBlocks::NativeText(text.c_str());
    if (Utf8(native.c_str()) != text)
        return BML_ERROR_TYPE_MISMATCH;
    if (value.type == CKPGUID_MESSAGE) {
        auto *manager = ck->GetMessageManager();
        if (!manager)
            return BML_ERROR_UNAVAILABLE;
        CKMessageType id = manager->AddMessageType(native.data());
        if (id < 0)
            return BML_ERROR_FAIL;
        value.Save(&id, sizeof id);
    } else
        value.Save(native.c_str(), native.size() + 1);
    return BML_OK;
}

int Write(ModContext &host, Block &b, CKParameter *p, Value value, ObjectInputs &objects) {
    if (!p)
        return BML_ERROR_NOT_FOUND;
    auto guid = p->GetGUID();
    if (value.type == CKPGUID_OBJECT || value.type == CKPGUID_3DENTITY) {
        if (value.type == CKPGUID_3DENTITY && guid != value.type)
            return BML_ERROR_TYPE_MISMATCH;
        auto *type = b.ck->GetParameterManager()->GetParameterTypeDescription(guid);
        if (!type || !type->Cid)
            return BML_ERROR_TYPE_MISMATCH;
        auto ref = value.As<Ref>();
        CKObject *obj = Null(ref) ? nullptr : host.ObjectRefs().Resolve(ref);
        if (!Null(ref) && !NamedBlocks::Live(b.ck, obj, type->Cid))
            return BML_ERROR_OBJECT_INVALID;
        auto [slot, inserted] = objects.try_emplace(p);
        if (!b.Set(p, obj ? obj->GetID() : CK_ID(0))) {
            if (inserted)
                objects.erase(slot);
            return BML_ERROR_FAIL;
        }
        slot->second = ref;
        return BML_OK;
    }
    if (int rc = value.Convert(guid))
        return rc;
    if (int rc = NativeValue(b.ck, value))
        return rc;
    if (guid == CKPGUID_STRING)
        return p->SetStringValue(reinterpret_cast<char *>(value.bytes.data())) == CK_OK
                   ? BML_OK
                   : BML_ERROR_FAIL;
    if (p->GetDataSize() != static_cast<int>(value.bytes.size()))
        return BML_ERROR_TYPE_MISMATCH;
    return p->SetValue(value.bytes.data(), static_cast<int>(value.bytes.size())) == CK_OK
               ? BML_OK
               : BML_ERROR_FAIL;
}

// Reject unrepresentable outputs before the first (possibly irreversible) step.
// Capture must still check the actual values and layout after execution.
int CheckOutputs(Block &b) {
    for (int i = 0; i < b.bb->GetOutputCount(); ++i)
        if (!b.bb->GetOutput(i))
            return BML_ERROR_NOT_FOUND;
    for (int i = 0; i < b.bb->GetOutputParameterCount(); ++i) {
        auto *p = b.bb->GetOutputParameter(i);
        if (!p)
            return BML_ERROR_NOT_FOUND;
        auto g = p->GetGUID();
        if (g == CKPGUID_STRING ||
            (g == CKPGUID_MESSAGE && p->GetDataSize() == sizeof(CKMessageType)))
            continue;
        auto *desc = b.ck->GetParameterManager()->GetParameterTypeDescription(g);
        auto size = desc && desc->Cid ? sizeof(CK_ID) : FixedSize(g, b.ck);
        if (!size || p->GetDataSize() != static_cast<int>(size))
            return BML_ERROR_TYPE_MISMATCH;
    }
    return BML_OK;
}

int ReadParameter(ModContext &host, CKParameter *p, Value &value,
                  CKParameterIn *input = nullptr) {
    if (!p)
        return BML_ERROR_NOT_FOUND;
    auto g = p->GetGUID();
    auto *desc = host.GetCKContext()->GetParameterManager()->GetParameterTypeDescription(g);
    const auto *data = p->GetReadDataPtr();
    int bytes = p->GetDataSize();
    if (bytes < 0 || (!data && bytes))
        return BML_ERROR_UNAVAILABLE;
    if (desc && desc->Cid) {
        if (bytes != sizeof(CK_ID))
            return BML_ERROR_TYPE_MISMATCH;
        CK_ID id{};
        std::memcpy(&id, data, sizeof id);
        Ref ref{};
        if (id) {
            auto *obj = host.GetCKContext()->GetObject(id);
            if (!NamedBlocks::Live(host.GetCKContext(), obj, desc->Cid))
                return BML_ERROR_OBJECT_INVALID;
            ref = host.ObjectRefs().Issue(obj);
            if (!ref.Domain)
                return BML_ERROR_OBJECT_INVALID;
        }
        // Validate the actual source above, but expose only the input's declared type.
        const auto declared = input ? input->GetGUID() : g;
        value.type = declared == CKPGUID_3DENTITY && g == declared ? declared : CKPGUID_OBJECT;
        value.Save(&ref, sizeof ref);
    } else if (g == CKPGUID_MESSAGE) {
        CKMessageType id{};
        if (bytes != sizeof id)
            return BML_ERROR_TYPE_MISMATCH;
        std::memcpy(&id, data, sizeof id);
        auto *manager = host.GetCKContext()->GetMessageManager();
        auto *name = manager && id >= 0 && id < manager->GetMessageTypeCount()
                         ? manager->GetMessageTypeName(id)
                         : nullptr;
        if (!name)
            return BML_ERROR_NOT_FOUND;
        const auto text = Utf8(name);
        if (!utils::IsValidUtf8(text))
            return BML_ERROR_TYPE_MISMATCH;
        value.type = g;
        value.Save(text.data(), text.size());
    } else if (g == CKPGUID_STRING) {
        const char *text = bytes ? static_cast<const char *>(data) : "";
        auto n = strnlen(text, bytes);
        auto str = Utf8(std::string(text, n).c_str());
        if (!utils::IsValidUtf8(str))
            return BML_ERROR_TYPE_MISMATCH;
        value.type = g;
        value.Save(str.data(), str.size());
    } else {
        if (g == CKPGUID_OBJECT)
            return BML_ERROR_TYPE_MISMATCH;
        if (int rc = value.Assign({{g.d1, g.d2}, data, static_cast<size_t>(bytes)},
                                  host.GetCKContext()))
            return rc;
    }
    return BML_OK;
}

int Capture(ModContext &host, CKBehavior *node, Snapshot &s) {
    for (int i = 0; i < node->GetOutputCount(); ++i) {
        auto *io = node->GetOutput(i);
        if (!io)
            return BML_ERROR_NOT_FOUND;
        s.signals.emplace_back(Utf8(io->GetName()), io->IsActive() != FALSE);
    }
    for (int i = 0; i < node->GetOutputParameterCount(); ++i) {
        auto *p = node->GetOutputParameter(i);
        if (!p)
            return BML_ERROR_NOT_FOUND;
        Value value;
        if (int rc = ReadParameter(host, p, value))
            return rc;
        s.values.emplace_back(Utf8(p->GetName()), std::move(value));
    }
    return BML_OK;
}

// Settings are applied before the inputs of their stage, even when the author
// supplied a Pin first. Each explicit refresh starts a new layout stage.
int ResolveParameter(Block &b, const Assignment &a, CKParameter *&p) {
    auto *bb = b.bb;
    int at{};
    if (a.kind == Kind::Pin) {
        if (int rc = Locate(
                a.key, bb->GetInputParameterCount(),
                [&](int i) { return bb->GetInputParameter(i); }, at))
            return rc;
        p = b.Pin(at);
    } else if (a.kind == Kind::Setting) {
        int n = 0;
        while (b.Setting(n))
            ++n;
        if (int rc = Locate(a.key, n, [&](int i) { return b.Setting(i); }, at))
            return rc;
        p = b.Setting(at);
    } else {
        if (int rc = Locate(
                a.key, bb->GetLocalParameterCount(),
                [&](int i) { return bb->GetLocalParameter(i); }, at))
            return rc;
        p = bb->GetLocalParameter(at);
        for (int j = 0; auto *setting = b.Setting(j); ++j)
            if (p == setting)
                return BML_ERROR_TYPE_MISMATCH;
    }
    return p ? BML_OK : BML_ERROR_NOT_FOUND;
}

// Resolve names and indices against the same layout. A superseded literal
// must not retain an object dependency or cause a stale-object failure.
using Cursor = std::vector<Assignment>::const_iterator;

int Apply(ModContext &host, Block &b, Cursor begin, Cursor end, bool settings,
          ObjectInputs &objects) {
    std::vector<std::pair<CKParameter *, const Value *>> pending;
    for (auto it = begin; it != end; ++it) {
        if ((it->kind == Kind::Setting) != settings)
            continue;
        CKParameter *parameter = nullptr;
        if (int rc = ResolveParameter(b, *it, parameter))
            return rc;
        auto previous = std::find_if(pending.begin(), pending.end(),
                                     [&](const auto &write) { return write.first == parameter; });
        if (previous != pending.end())
            previous->second = &it->value;
        else
            pending.emplace_back(parameter, &it->value);
    }
    for (auto [parameter, value] : pending)
        if (int rc = Write(host, b, parameter, *value, objects))
            return rc;
    return BML_OK;
}

struct Prepared;

struct Route {
    CKBehaviorIO *to;
    Prepared *leaf;
    int delay, remaining = 0;
};

struct Prepared {
    Block block;
    bool editing = false;
    enum class Managed { None, Load, Force };
    Managed managed = Managed::None;
    bool rename = false;
    std::unique_ptr<Value[]> loaded;
    Ref owner{}, target{};
    ObjectInputs objects;
    int entry = 0;
    std::shared_ptr<const GraphData> graph;
    std::vector<std::unique_ptr<Prepared>> children;
    std::vector<Prepared *> leaves;
    std::vector<Route> routes;
    std::multimap<CKBehaviorIO *, size_t> outgoing;

    Prepared &Child(size_t i) { return i ? *children[i - 1] : *this; }

    Prepared(CKContext *ck, ContextId ctx) : block(ck, ctx) {}

    int CheckObjects(ModContext &host) const {
        for (const auto &child : children) {
            if (!child->block.Valid())
                return BML_ERROR_OBJECT_INVALID;
            if (!Null(child->target) && !Resolve(host, child->target))
                return BML_ERROR_INVALID_TARGET;
            if (int rc = child->CheckObjects(host))
                return rc;
        }
        for (const auto &[parameter, ref] : objects)
            if (!Null(ref) && !host.ObjectRefs().Resolve(ref))
                return BML_ERROR_OBJECT_INVALID;
        return BML_OK;
    }
};

int LocatePort(CKBehavior *node, uint32_t kind, const Selector &key, int &index) {
    switch (kind) {
    case BML_BEHAVIOR_IN:
        return Locate(key, node->GetInputCount(), [&](int i) { return node->GetInput(i); }, index);
    case BML_BEHAVIOR_OUT:
        return Locate(
            key, node->GetOutputCount(), [&](int i) { return node->GetOutput(i); }, index);
    case BML_BEHAVIOR_PIN:
        return Locate(
            key, node->GetInputParameterCount(), [&](int i) { return node->GetInputParameter(i); },
            index);
    case BML_BEHAVIOR_POUT:
        return Locate(
            key, node->GetOutputParameterCount(),
            [&](int i) { return node->GetOutputParameter(i); }, index);
    case BML_BEHAVIOR_TARGET:
        return node->IsUsingTarget() && node->GetTargetParameter() ? BML_OK : BML_ERROR_NOT_FOUND;
    case BML_BEHAVIOR_LOCAL:
        if (int rc = Locate(
                key, node->GetLocalParameterCount(),
                [&](int i) { return node->GetLocalParameter(i); }, index))
            return rc;
        return BML_OK;
    default:
        return BML_ERROR_INVALID_PARAMETER;
    }
}

int PrepareBlock(ModContext &host, const Description &d, Prepared &prepared, CKBeObject *parent) {
    auto &b = prepared.block;
    if (prepared.managed == Prepared::Managed::None &&
        (d.prototype == VT_NARRATIVES_OBJECTLOAD ||
         (d.prototype == PHYSICS_RT_PHYSICSFORCE && !prepared.editing)))
        return BML_ERROR_ACCESS_DENIED;
    auto *target = d.target ? Resolve(host, *d.target) : nullptr;
    if (d.target && !target)
        return BML_ERROR_INVALID_TARGET;
    if (target)
        prepared.target = *d.target;
    auto begin = d.assignments.begin();
    auto last = d.assignments.end();
    auto boundary = [&] {
        return std::find_if(begin, last,
                            [](const Assignment &a) { return a.kind == Kind::Refresh; });
    };
    auto end = boundary();
    int status = BML_OK;
    auto settings = [&] {
        if (target &&
            (!b.bb->IsTargetable() || !CKIsChildClassOf(target, b.bb->GetCompatibleClassID()))) {
            status = BML_ERROR_INVALID_TARGET;
            return false;
        }
        return (status = Apply(host, b, begin, end, true, prepared.objects)) == BML_OK;
    };
    if (!b.Create(d.prototype, parent, target, settings, false))
        return status ? status : BML_ERROR_FAIL;
    while (true) {
        const bool refresh = end != last || std::any_of(begin, end, [](const Assignment &a) {
                                 return a.kind == Kind::Setting;
                             });
        if (refresh && !b.Notify(CKM_BEHAVIORSETTINGSEDITED))
            return BML_ERROR_FAIL;
        if (int rc = Apply(host, b, begin, end, false, prepared.objects))
            return rc;
        if (end == last)
            break;
        begin = std::next(end);
        end = boundary();
        if (!settings())
            return status;
    }
    if (!b.Notify(CKM_BEHAVIOREDITED))
        return BML_ERROR_FAIL;
    if (!Null(prepared.owner) && !Resolve(host, prepared.owner))
        return BML_ERROR_INVALID_OWNER;
    if (!Null(prepared.target) && !Resolve(host, prepared.target))
        return BML_ERROR_INVALID_TARGET;
    if (int rc = prepared.CheckObjects(host))
        return rc;
    return BML_OK;
}

#include "GraphRun.inl"
#include "ManagedBlocks.inl"

// Resolve the same final layout and caller obligations for all execution modes.
int Prepare(ModContext &host, const Request &r, Prepared &prepared, bool synchronous,
            bool scene = false) {
    Description d;
    if (int rc = Visit<Description>(0, r.Description, [&](const Description &s) {
            d = s;
            return BML_OK;
        }))
        return rc;
    if (scene && !d.graph)
        return BML_ERROR_TYPE_MISMATCH;
    if (r.HasOwner > 1 || (!r.HasOwner && !Null(r.Owner)))
        return BML_ERROR_INVALID_PARAMETER;
    CKBeObject *parent = r.HasOwner ? Resolve(host, r.Owner) : nullptr;
    if ((r.HasOwner || d.policy == BML_BEHAVIOR_OWNER_REQUIRED) && !parent)
        return BML_ERROR_INVALID_OWNER;
    auto *target = d.target ? Resolve(host, *d.target) : nullptr;
    if (d.target && !target)
        return BML_ERROR_INVALID_TARGET;
    if (!parent && d.policy == BML_BEHAVIOR_OWNER_TARGET) {
        if (!target)
            return BML_ERROR_INVALID_OWNER;
        parent = target;
    }
    if (scene && !parent)
        return BML_ERROR_INVALID_OWNER;
    if (parent)
        prepared.owner = r.HasOwner ? r.Owner : *d.target;
    if (int rc = IdentifyManaged(d, prepared))
        return rc;
    if (int rc = PrepareNode(host, d, prepared, prepared, parent))
        return rc;
    if (prepared.graph)
        if (int rc = prepared.CheckObjects(host))
            return rc;
    auto &b = prepared.block;
    if (scene && !b.bb->GetInputCount())
        return BML_OK;
    auto &input = prepared.entry;
    if (int rc =
            Locate(d.entry, b.bb->GetInputCount(), [&](int i) { return b.bb->GetInput(i); }, input))
        return rc;
    if (synchronous && d.prototype == VT_LOGICS_KEEPACTIVE && input == 0)
        return BML_ERROR_REQUIRES_CONTINUATION;
    if (prepared.managed != Prepared::Managed::None)
        return ValidateManaged(host, prepared);
    return CheckOutputs(b);
}

struct Sink {
    std::optional<Value> value;
    int error = BML_OK;
};

int BML_CDECL Emit(void *sink, const BML_BehaviorValue *v) {
    if (!sink)
        return BML_ERROR_INVALID_PARAMETER;
    auto &s = *static_cast<Sink *>(sink);
    if (s.error)
        return s.error;
    if (!v || s.value)
        return s.error = BML_ERROR_INVALID_PARAMETER;
    return s.error = Runtime::Guard([&] {
        return s.value.emplace().Assign(*v, BML_GetModContext()->GetCKContext());
    });
}

int Perform(ContextId ctx, const Request *request, Id *out) {
    if (!request || request->StructSize < sizeof(Request))
        return BML_ERROR_INVALID_PARAMETER;
    auto r = *request;
    return NamedBlocks::Run(ctx, [&](ModContext &host, bool) -> int {
        Mutation scope;
        Prepared prepared(host.GetCKContext(), ctx);
        if (int rc = Prepare(host, r, prepared, true))
            return rc;
        if (!out)
            return BML_OK;
        auto &block = prepared.block;
        if (int rc = RunPrepared(host, prepared, prepared.entry))
            return rc;
        if (block.pending)
            return BML_ERROR_REQUIRES_CONTINUATION;
        Snapshot s;
        if (int rc = CapturePrepared(host, prepared, s))
            return rc;
        if (!r.Extract)
            return Store(ctx, std::move(s), out);
        Id raw{};
        if (int rc = Store(ctx, std::move(s), &raw))
            return rc;
        Borrow borrow{ctx, raw};
        Sink sink;
        if (int rc = r.Extract(r.UserData, ctx, raw, Emit, &sink))
            return rc;
        if (sink.error)
            return sink.error;
        return Store(ctx, sink.value ? std::move(*sink.value) : Value{}, out);
    });
}

int BML_CDECL Validate(ContextId ctx, const Request *request) {
    return Perform(ctx, request, nullptr);
}

int BML_CDECL Call(ContextId ctx, const Request *request, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return Perform(ctx, request, out);
}

void DrainPatches();
void DrainScripts();

void DrainIfReady() noexcept {
    if (!BML_GetModContext() || !BML_GetModContext()->IsMainThread() || !CanEditNow())
        return;
    (void)Runtime::Guard([] {
        DrainScripts();
        DrainPatches();
        return BML_OK;
    });
}

#include "Snapshots.inl"
#include "Hooks.inl"
#include "Patches.inl"
#include "Scripts.inl"
#include "Runs.inl"
#include "Ports.inl"
} // namespace

bool CanEditNow() noexcept {
    return !executionDepth && !GraphDetail::Blocked(nullptr);
}

void Advance() noexcept {
    DrainScripts();
    DrainPatches();
    AdvanceFrame();
}

const BML_BehaviorInterface &Calls() noexcept {
    static const BML_BehaviorInterface api{
        BML_IFACE_HEADER(BML_BehaviorInterface, BML_BEHAVIOR_INTERFACE_ID, BML_BEHAVIOR_INTERFACE_MAJOR, BML_BEHAVIOR_INTERFACE_MINOR),
        CreateBlock,
        CreateGraph,
        CopyDescription,
        SetPolicy,
        SetEntry,
        Assign<Kind::Setting>,
        Assign<Kind::Pin>,
        Assign<Kind::Local>,
        SetTarget,
        Refresh,
        Validate,
        IsValid,
        Retain,
        Release,
        Call,
        Start,
        Spawn,
        ReadValue,
        OutputActive,
        GetOutput,
        TaskState,
        TaskResult,
        CancelTask,
        OnOutput,
        Unsubscribe,
        InstanceRef,
        LockInstance,
        Activate,
        ActivateSceneReset,
        IsActive,
        CloseInstance,
        Port,
        WriteValue,
        CreateScript,
        ChangeScript<1>,
        ChangeScript<0>,
        ChangeScript<2>,
        InspectScript,
        CloseScript,
        Inspect,
        InspectChild,
        ReadName,
        Count,
        At,
        Find<0>,
        Find<1>,
        Find<2>,
        Adjacent<true, false>,
        Adjacent<false, false>,
        Adjacent<true, true>,
        Adjacent<false, true>,
        FindEndOfChain,
        LinkInfo,
        MakeRef,
        BeginEdit,
        Add,
        AddLocal,
        AddGraphPort,
        Set,
        Flow,
        BindTo,
        ShareTo,
        Push,
        Disconnect,
        Reconnect,
        Insert,
        RefreshNode,
        RegisterHook<HookSite::Edge>,
        RegisterHook<HookSite::Before>,
        RegisterHook<HookSite::After>,
        RegisterHook<HookSite::Tap>,
        CreateHook,
        HookNode,
        HookDeltaTime,
        HookInputActive,
        HookIsSkipped,
        Skip,
        ActivateOutput,
        ActivateAllOutputs,
        Commit,
        ResolveSymbol,
        SetEnabled,
        Replace,
        ClosePatch,
        DataSource};
    return api;
}

void Deleted(uint32_t slot) noexcept {
    if (!slot)
        return;
    if (!patches.empty())
        checkPatches = true;
    if (!scripts.empty())
        checkScripts = true;
    Runtime::Guard([&] {
        for (const auto &[id, run] : running)
            if (slot == run->owner.Slot || slot == run->target.Slot ||
                slot == run->block.identity.id)
                ready.insert(id);
        return BML_OK;
    });
}

void Retire(BML_ModContextHandle ctx) noexcept {
    RetirePatches(ctx);
    RetireScripts(ctx);
    RetireExecutions(ctx);
    decltype(items) retired;
    std::lock_guard lock(mutex);
    for (auto it = items.begin(); it != items.end();) {
        auto current = it++;
        if (current->second.owner && (!ctx || current->second.owner == ctx))
            retired.insert(items.extract(current));
    }
}
} // namespace BML::BehaviorRuntime

namespace BML {
CKBehavior *GraphRuntime::Native(const NodeRef &node) {
    using namespace BehaviorRuntime;
    const auto &h = BehaviorDetail::Tokens::Get(node);
    Live live;
    if (h.status || !Lookup(h.ctx, h.id, live) || live.kind != UINT32_MAX || !Current(live))
        return nullptr;
    return live.layout.node.Get<CKBehavior>();
}

CKBehavior *GraphRuntime::Native(const NodeView &node) {
    using namespace BehaviorRuntime;
    const auto &h = BehaviorDetail::Tokens::Get(node);
    BehaviorRuntime::View v;
    if (h.status || !Lookup(h.ctx, h.id, v) || v.role != Role::Node || v.image->view)
        return nullptr;
    return v.image->nodes[v.address.node].node.Get<CKBehavior>();
}

int GraphRuntime::Extend(Edit &edit, std::function<int(uint64_t)> fn) {
    const auto &h = edit.Data();
    if (h.status)
        return h.status;
    return BehaviorRuntime::Author(h.ctx, h.id, [&](BehaviorRuntime::GraphData &g) -> int {
        if (!fn || g.extend)
            return BML_ERROR_INVALID_PARAMETER;
        g.extend = std::move(fn);
        return BML_OK;
    });
}
} // namespace BML
