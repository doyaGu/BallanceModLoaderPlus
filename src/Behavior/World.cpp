#include "Behavior/World.h"
#include "Behavior/Calls.h"
#include "Behavior/Scene.h"
#include "Behavior/Engine/Scope.h"
#include "Behavior/Engine/Attach.h"
#include "Behavior/NamedBlocks.h"
#include "Loader/ModContext.h"
#include "Behavior/Host.h"
#include "BML/Guids/Hooks.h"

#include "BML/ILogger.h"
#include <map>
#include <set>
#include <functional>

namespace BML {
namespace {
using namespace GraphDetail;
using Token = uint64_t;
using Ref = BML_ObjectRef;

struct Listener {
    Token patch;
    Callback callback;
    bool disabled = false;
};
struct Placement {
    Ref self{}, original{}, tail{}, input{}, target{}, graph{};
    std::vector<Listener> listeners;
    bool custom = false;
};
struct Change {
    Token owner;
    Ref root;
    bool closing = false, published = false;
    struct Undo {
        const char *operation;
        std::function<bool()> apply;
    };
    std::vector<Undo> undo;
    std::vector<Ref> changed, locals, adopted, links;
    std::vector<std::function<bool()>> checks;
};
auto LinkKey(Ref link) {
    return std::pair{link.Slot, link.Generation};
}
struct GraphState {
    Token sequence = 0, current = 0;
    unsigned inFlight = 0;
    bool restoring = false, pending = false;
    CKBehavior *loading = nullptr;
    std::vector<Ref> activeRoots;
    std::map<Token, Change> changes;
    std::map<CKBehavior *, Placement> hooks;
    std::map<CKBehaviorLink *, CKBehavior *> shims;
    std::map<std::pair<uint32_t, uint32_t>, Token> redirects;
    std::map<CKBehavior *, Token> revisions;
};
GraphState state;
ModContext *Host() {
    return BML_GetModContext();
}
CKContext *World() {
    return Host() ? Host()->GetCKContext() : nullptr;
}
bool SystemOwner(Token h) {
    return h && Host() && Host()->LoaderContextHandle() == h;
}
int Access(Token h) {
    if (!Host() || !World())
        return BML_ERROR_UNAVAILABLE;
    if (!Host()->IsMainThread())
        return BML_ERROR_WRONG_THREAD;
    if (SystemOwner(h))
        return BML_OK;
    if (!h)
        return BML_ERROR_INVALID_HANDLE;
    return Runtime::CheckAccess(h, Runtime::Access::Borrow);
}
Ref Save(CKObject *o) {
    return Host() ? Host()->ObjectRefs().Issue(o) : Ref{};
}
template <class T = CKObject> T *Get(Ref r) {
    return Host() ? static_cast<T *>(Host()->ObjectRefs().Resolve(r)) : nullptr;
}
void Report(const char *text, Token k) {
    if (Host() && Host()->GetLogger())
        Host()->GetLogger()->Error("Behavior patch %llu: %s", static_cast<unsigned long long>(k), text);
}
template <class F> int Guard(F fn) noexcept {
    try {
        return fn();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}
template <class T, class F> T *Make(F fn) noexcept {
    try {
        return fn();
    } catch (...) {
        return nullptr;
    }
}
Change *Current(Token key) {
    if (!key || state.current != key || state.restoring)
        return nullptr;
    return &state.changes.at(key);
}
bool Inside(CKBehavior *n, CKBehavior *graph) {
    while (n) {
        if (n == graph)
            return true;
        auto *parent = n->GetParent();
        if (parent == n)
            return false;
        n = parent;
    }
    return false;
}
CKBehavior *TopRoot(CKBehavior *n) {
    while (n) {
        auto *parent = n->GetParent();
        if (!parent || parent == n)
            return n;
        n = parent;
    }
    return nullptr;
}
bool InFlightRoot(CKBehavior *graph) {
    if (!state.inFlight)
        return false;
    auto *root = TopRoot(graph);
    if (!root)
        return true;
    return std::any_of(state.activeRoots.begin(), state.activeRoots.end(),
                       [&](Ref active) { return Get<CKBehavior>(active) == root; });
}

bool AdoptedBy(const Change &change, CKBehavior *node) {
    if (!node)
        return false;
    for (auto ref : change.adopted)
        if (Inside(node, Get<CKBehavior>(ref)))
            return true;
    return false;
}

bool Allowed(Change &c, CKBehavior *node) {
    return node && node->GetCKContext() == World() &&
           (SystemOwner(c.owner) || Inside(node, Get<CKBehavior>(c.root)));
}
bool Mark(Change &c, CKBehavior *node) {
    if (!Allowed(c, node))
        return false;
    auto ref = Save(node);
    if (!ref.Domain)
        return false;
    if (std::none_of(c.changed.begin(), c.changed.end(), [&](auto r) { return r.Slot == ref.Slot; }))
        c.changed.push_back(ref);
    return true;
}
bool Notify(CKBehavior *n, CKDWORD message = CKM_BEHAVIOREDITED) {
    if (!n)
        return false;
    auto ref = Save(n);
    Scope scope(World(), n);
    int result = n->CallCallbackFunction(message);
    bool valid = result != CKBR_ATTACHFAILED && result != CKBR_DETACHFAILED && result != CKBR_LOCKED &&
           result != CKBR_INFINITELOOP && result < CKBR_GENERICERROR && Get(ref) == n;
    if (!valid && Get(ref) && Host()->GetLogger())
        Host()->GetLogger()->Error("Behavior notification %u rejected by %s (%d)", message, n->GetName(), result);
    return valid;
}
bool Visible(CKBehavior *n) {
    auto it = state.hooks.find(n);
    return it == state.hooks.end() || it->second.custom;
}
Placement *Shim(CKBehaviorLink *l) {
    auto it = state.shims.find(l);
    if (it == state.shims.end())
        return nullptr;
    auto found = state.hooks.find(it->second);
    if (found == state.hooks.end() || Get(found->second.original) != l)
        return nullptr;
    return &found->second;
}
bool Endpoints(CKBehaviorLink *l, Edge *e) {
    if (!l || !e)
        return false;
    *e = {};
    auto *from = l->GetInBehaviorIO(), *to = l->GetOutBehaviorIO();
    if (!from || !to || !Visible(from->GetOwner()))
        return false;
    if (auto *p = Shim(l)) {
        auto *tail = Get<CKBehaviorLink>(p->tail);
        if (!tail || to != Get(p->input))
            return false;
        to = tail->GetOutBehaviorIO();
    }
    if (!to || !Visible(to->GetOwner()))
        return false;
    *e = {from, to};
    return true;
}
CKBehavior *Graph(CKBehaviorIO *port, bool source) {
    auto *n = port ? port->GetOwner() : nullptr;
    if (!n)
        return nullptr;
    return (port->GetType() == CK_BEHAVIORIO_OUT) == source ? n->GetParent() : n;
}
bool Loop(CKBehaviorIO *source, CKBehaviorIO *dest, CKBehaviorLink *omit = nullptr) {
    auto *graph = Graph(source, true);
    std::vector<CKBehavior *> work{dest->GetOwner()};
    std::set<CKBehavior *> seen;
    while (!work.empty()) {
        auto *n = work.back();
        work.pop_back();
        if (n == graph || !seen.insert(n).second)
            continue;
        if (n == source->GetOwner())
            return true;
        for (int i = 0; i < graph->GetSubBehaviorLinkCount(); ++i) {
            auto *l = graph->GetSubBehaviorLink(i);
            Edge e{};
            if (l != omit && Endpoints(l, &e) && e.from->GetOwner() == n)
                work.push_back(e.to->GetOwner());
        }
    }
    return false;
}
bool RemoveLink(CKBehavior *graph, CKBehaviorLink *l) {
    if (!l)
        return true;
    if (!graph || graph->RemoveSubBehaviorLink(l) != l)
        return false;
    World()->DestroyObject(l);
    return true;
}
// A dynamic script can contain an ordinary child whose ports survive the
// script. Never follow its former connections through a destroyed graph.
void DestroyOrphanLink(Ref ref) {
    auto *link = Get<CKBehaviorLink>(ref);
    if (!link)
        return;
    struct Links : XSObjectPointerArray {
        static void Erase(XSObjectPointerArray &links, CKBehaviorLink *l) {
            // CK owns this array. XSArray::Remove would reallocate it in our CRT.
            auto *begin = links.*(&Links::m_Begin);
            auto *&end = links.*(&Links::m_End);
            for (auto *it = begin; it != end; ++it) {
                if (*it != l)
                    continue;
                std::move(it + 1, end, it);
                *--end = nullptr;
                return;
            }
        }
    };
    struct Source : CKBehaviorIO {
        static void Remove(CKBehaviorIO *io, CKBehaviorLink *l) {
            Links::Erase(io->*(&Source::m_Links), l);
        }
    };
    struct Endpoints : CKBehaviorLink {
        static void Clear(CKBehaviorLink *l) {
            l->*(&Endpoints::m_InIO) = nullptr;
            l->*(&Endpoints::m_OutIO) = nullptr;
        }
    };
    // CK can retain a dangling endpoint. Compare addresses before dereferencing.
    auto *source = link->GetInBehaviorIO();
    const int count = World()->GetObjectsCountByClassID(CKCID_BEHAVIORIO);
    auto *ids = World()->GetObjectsListByClassID(CKCID_BEHAVIORIO);
    for (int i = 0; ids && source && i < count; ++i) {
        if (World()->GetObject(ids[i]) == source) {
            Source::Remove(source, link);
            break;
        }
    }
    Endpoints::Clear(link);
    World()->DestroyObject(link);
}

CKBehaviorLink *Add(CKBehavior *graph, CKBehaviorIO *from, CKBehaviorIO *to, int delay) {
    // Match the lifetime of the source's outgoing list. A dynamic link on
    // an ordinary child would also interfere with CK2's deferred deletion of
    // ordinary objects queued after the dynamic parent.
    const bool dynamic = graph->IsDynamic() && from->GetOwner()->IsDynamic();
    auto *l = static_cast<CKBehaviorLink *>(World()->CreateObject(
        CKCID_BEHAVIORLINK, nullptr, CK_OBJECTCREATION_Dynamic(dynamic)));
    if (!l)
        return nullptr;
    l->SetInitialActivationDelay(delay);
    l->SetActivationDelay(delay);
    if (l->SetInBehaviorIO(from) != CK_OK || l->SetOutBehaviorIO(to) != CK_OK ||
        graph->AddSubBehaviorLink(l) != CK_OK) {
        World()->DestroyObject(l);
        return nullptr;
    }
    return l;
}

CKBehaviorLink *AddLink(Token k, CKBehaviorIO *from, CKBehaviorIO *to, int delay, Flow mode) {
    return Make<CKBehaviorLink>([&]() -> CKBehaviorLink * {
        auto *c = Current(k);
        auto *g = Graph(from, true);
        bool sameGraph = g && Graph(to, false) == g;
        if (!c || !sameGraph || delay < 0 || !Mark(*c, g) || (mode != Flow::AllowCycle && Loop(from, to))) {
            if (c && Host()->GetLogger())
                Host()->GetLogger()->Error("Link %s -> %s rejected (%s)", from ? from->GetOwner()->GetName() : "-",
                     to ? to->GetOwner()->GetName() : "-", sameGraph ? "cycle or invalid delay/owner" : "graph mismatch");
            return nullptr;
        }
        auto ref = std::make_shared<Ref>();
        auto root = Save(g), a = Save(from), b = Save(to);
        auto matches = [=] {
            auto *l = Get<CKBehaviorLink>(*ref);
            Edge e{};
            return Endpoints(l, &e) && e.from == Get(a) && e.to == Get(b) &&
                   l->GetInitialActivationDelay() == delay;
        };
        c->checks.push_back(matches);
        c->undo.emplace_back("link", [=] {
            auto *l = Get<CKBehaviorLink>(*ref);
            if (!l)
                return true;
            if (Shim(l) || state.redirects.count(LinkKey(*ref)) || !matches())
                return false;
            return RemoveLink(Get<CKBehavior>(root), l);
        });
        const bool survives = g->IsDynamic() && !from->GetOwner()->IsDynamic();
        if (survives)
            c->links.emplace_back();
        auto *l = Add(g, from, to, delay);
        *ref = Save(l);
        if (survives)
            c->links.back() = *ref;
        if (l && !ref->Domain) {
            RemoveLink(g, l);
            return nullptr;
        }
        return l;
    });
}
bool Move(CKBehaviorLink *l, CKBehaviorIO *from, CKBehaviorIO *to) {
    auto *shim = Shim(l);
    auto *last = shim ? Get<CKBehaviorLink>(shim->tail) : l;
    auto *old = l->GetInBehaviorIO();
    if (!last || !from || !to)
        return false;
    if (old != from && l->SetInBehaviorIO(from) != CK_OK)
        return false;
    if (last->GetOutBehaviorIO() != to && last->SetOutBehaviorIO(to) != CK_OK) {
        l->SetInBehaviorIO(old);
        return false;
    }
    if (shim)
        shim->target = Save(to);
    return true;
}
int Redirect(Token k, CKBehaviorLink *l, CKBehaviorIO *from, CKBehaviorIO *to, Flow mode) {
    return Guard([&] {
        auto *c = Current(k);
        auto *g = Graph(from, true);
        Edge old{};
        if (!c || !g || !Endpoints(l, &old) || Graph(old.from, true) != g || Graph(to, false) != g ||
            !Mark(*c, g))
            return BML_ERROR_INVALID_PARAMETER;
        Ref obj = Save(l);
        if (!obj.Domain)
            return BML_ERROR_OBJECT_INVALID;
        auto link = LinkKey(obj);
        if (state.redirects.count(link))
            return BML_ERROR_ALREADY_EXISTS;
        if (mode != Flow::AllowCycle && Loop(from, to, l))
            return BML_ERROR_INVALID_PARAMETER;
        Ref a = Save(old.from), b = Save(old.to), u = Save(from), v = Save(to);
        auto matches = [=] {
            Edge e{};
            return Endpoints(Get<CKBehaviorLink>(obj), &e) && e.from == Get(u) && e.to == Get(v);
        };
        c->checks.push_back(matches);
        c->undo.emplace_back("redirect", [=] {
            if (!state.redirects.count(link) || state.redirects.at(link) != k)
                return true;
            if (Get(obj) && (!matches() || !Move(l, Get<CKBehaviorIO>(a), Get<CKBehaviorIO>(b))))
                return false;
            state.redirects.erase(link);
            return true;
        });
        state.redirects.emplace(link, k);
        if (!Move(l, from, to)) {
            state.redirects.erase(link);
            return BML_ERROR_FAIL;
        }
        return BML_OK;
    });
}
CKBehavior *NewNode(CKBehavior *g, CKGUID guid) {
    auto *n = static_cast<CKBehavior *>(World()->CreateObject(CKCID_BEHAVIOR, nullptr,
        CK_OBJECTCREATION_Dynamic(g->IsDynamic())));
    if (!n)
        return nullptr;
    if (n->InitFromGuid(guid) == CK_OK && (!n->IsTargetable() || n->UseTarget(TRUE) == CK_OK) &&
        (!g->GetOwner() || n->SetOwner(g->GetOwner(), FALSE) == CK_OK) &&
        Notify(n, CKM_BEHAVIORCREATE) && GraphDetail::AddChild(g, n) == CK_OK)
        return n;
    if (Host()->GetLogger())
        Host()->GetLogger()->Error("Could not attach %s to %s", n->GetName(), g->GetName());
    World()->DestroyObject(n);
    return nullptr;
}
bool RemoveNode(CKBehavior *graph, CKBehavior *n) {
    if (!n)
        return true;
    if (!graph || n->GetParent() != graph)
        return false;
    for (int i = 0; i < graph->GetSubBehaviorLinkCount(); ++i) {
        auto *l = graph->GetSubBehaviorLink(i);
        if ((l->GetInBehaviorIO() && l->GetInBehaviorIO()->GetOwner() == n) ||
            (l->GetOutBehaviorIO() && l->GetOutBehaviorIO()->GetOwner() == n))
            return false;
    }
    if (graph->RemoveSubBehavior(n) != n)
        return false;
    World()->DestroyObject(n);
    return true;
}
CKBehavior *Create(Token k, CKBehavior *g, CKGUID guid) {
    return Make<CKBehavior>([&]() -> CKBehavior * {
        auto *c = Current(k);
        if (!c || !Mark(*c, g))
            return nullptr;
        auto id = std::make_shared<Ref>();
        auto parent = Save(g);
        c->undo.emplace_back("node", [=] { return RemoveNode(Get<CKBehavior>(parent), Get<CKBehavior>(*id)); });
        auto *n = NewNode(g, guid);
        if (n) {
            *id = Save(n);
            if (!id->Domain) {
                RemoveNode(g, n);
                return nullptr;
            }
            if (!Mark(*c, n))
                return nullptr;
        }
        return n;
    });
}
CKBehaviorIO *AppendIO(Token k, CKBehavior *n, const char *name, bool output) {
    return Make<CKBehaviorIO>([&]() -> CKBehaviorIO * {
        auto *c = Current(k);
        if (!c || !Mark(*c, n))
            return nullptr;
        auto saved = std::make_shared<Ref>();
        auto ref = Save(n);
        int index = output ? n->GetOutputCount() : n->GetInputCount();
        auto check = [=] {
            auto *node = Get<CKBehavior>(ref);
            auto *io = Get(*saved);
            return node && io && io == (output ? node->GetOutput(index) : node->GetInput(index));
        };
        c->checks.push_back(check);
        c->undo.emplace_back("port", [=] {
            auto *node = Get<CKBehavior>(ref);
            auto *port = Get<CKBehaviorIO>(*saved);
            if (!node || !port)
                return true;
            auto ioInUse = [port](CKBehavior *graph) {
                if (!graph)
                    return false;
                for (int i = 0; i < graph->GetSubBehaviorLinkCount(); ++i) {
                    auto *l = graph->GetSubBehaviorLink(i);
                    if (l && (l->GetInBehaviorIO() == port || l->GetOutBehaviorIO() == port))
                        return true;
                }
                return false;
            };
            if (!check() || ioInUse(node) || ioInUse(node->GetParent()))
                return false;
            auto *io = output ? node->RemoveOutput(index) : node->RemoveInput(index);
            if (!io)
                return false;
            World()->DestroyObject(io);
            return true;
        });
        auto *io =
            output ? n->CreateOutput(const_cast<char *>(name)) : n->CreateInput(const_cast<char *>(name));
        *saved = Save(io);
        return io;
    });
}
CKObject *AppendParameter(Token k, CKBehavior *n, const char *name, CKGUID t, int kind) {
    return Make<CKObject>([&]() -> CKObject * {
        auto *c = Current(k);
        if (!c || !Mark(*c, n))
            return nullptr;
        auto saved = std::make_shared<Ref>();
        auto ref = Save(n);
        c->undo.emplace_back("parameter", [=] {
            auto *node = Get<CKBehavior>(ref);
            auto *p = Get(*saved);
            if (!node || !p)
                return true;
            CKObject *removed = nullptr;
            if (kind == 0) {
                int i = node->GetLocalParameterPosition(static_cast<CKParameterLocal *>(p));
                if (i >= 0)
                    removed = node->RemoveLocalParameter(i);
            } else if (kind == 1) {
                int i = node->GetInputParameterPosition(static_cast<CKParameterIn *>(p));
                if (i >= 0)
                    removed = node->RemoveInputParameter(i);
            } else {
                int i = node->GetOutputParameterPosition(static_cast<CKParameterOut *>(p));
                if (i >= 0)
                    removed = node->RemoveOutputParameter(i);
            }
            if (removed != p)
                return false;
            World()->DestroyObject(p);
            return true;
        });
        CKObject *p = nullptr;
        auto *s = const_cast<char *>(name);
        if (!kind)
            p = n->CreateLocalParameter(s, t);
        else if (kind == 1)
            p = n->CreateInputParameter(s, t);
        else
            p = n->CreateOutputParameter(s, t);
        *saved = Save(p);
        if (!kind)
            c->locals.push_back(*saved);
        return p;
    });
}
// CKParameterOut::SetValue normally propagates immediately. Borrow the destination
// array for the duration of a local write, preserving its order and allocator.
struct LocalWrite : CKParameterOut {
    static void Order(CKParameterOut *source, const std::vector<Ref> &slots) {
        auto member = &LocalWrite::m_Destinations;
        auto &list = source->*member;
        for (int i = 0; i < int(slots.size()); ++i)
            list[i] = Get(slots[i]);
    }
    static CKERROR Store(CKParameter *p, const void *bytes, int size) {
        if (p->GetClassID() != CKCID_PARAMETEROUT)
            return p->SetValue(bytes, size);
        auto member = &LocalWrite::m_Destinations;
        auto &destinations = static_cast<CKParameterOut *>(p)->*member;
        XSObjectPointerArray saved;
        destinations.Swap(saved);
        struct Restore {
            XSObjectPointerArray &a, &b;
            ~Restore() { a.Swap(b); }
        } restore{destinations, saved};
        return p->SetValue(bytes, size);
    }
};

int Write(CKParameter *p, GraphDetail::Value v) {
    if (!p || !v.data || p->GetCKContext() != World())
        return BML_ERROR_INVALID_PARAMETER;
    if (p->GetGUID() != v.type && !(v.object && v.type == CKPGUID_OBJECT))
        return BML_ERROR_TYPE_MISMATCH;
    CK_ID id = 0;
    if (v.object) {
        auto ref = *static_cast<const Ref *>(v.data);
        auto *obj = Get(ref);
        auto *desc = World()->GetParameterManager()->GetParameterTypeDescription(p->GetGUID());
        if (!desc || !desc->Cid)
            return BML_ERROR_TYPE_MISMATCH;
        if (ref.Domain && (!obj || !CKIsChildClassOf(obj, desc->Cid)))
            return BML_ERROR_OBJECT_INVALID;
        if (obj)
            id = obj->GetID();
        v.data = &id;
        v.bytes = sizeof(id);
    }
    if (v.type != CKPGUID_STRING && p->GetDataSize() != v.bytes)
        return BML_ERROR_TYPE_MISMATCH;
    if (LocalWrite::Store(p, v.data, v.bytes) != CK_OK)
        return BML_ERROR_FAIL;
    return BML_OK;
}
int ChangeSource(Token key, CKParameterIn *pin, CKObject *source) {
    return Guard([&] {
        auto *c = Current(key);
        if (!c || !pin || (source && source->GetCKContext() != World()) ||
            !Mark(*c, CKBehavior::Cast(pin->GetOwner())))
            return BML_ERROR_INVALID_PARAMETER;
        bool share = source && source->GetClassID() == CKCID_PARAMETERIN;
        if (share) {
            std::set<CKParameterIn *> visited;
            for (auto *p = static_cast<CKParameterIn *>(source); p; p = p->GetSharedSource())
                if (p == pin || !visited.insert(p).second)
                    return BML_ERROR_INVALID_PARAMETER;
        } else if (source && !CKIsChildClassOf(source, CKCID_PARAMETER))
            return BML_ERROR_TYPE_MISMATCH;
        auto slot = Save(pin), next = Save(source), old = Save(pin->GetDirectSource()),
             shared = Save(pin->GetSharedSource());
        auto expected = [=] {
            auto *p = Get<CKParameterIn>(slot);
            if (!source) return p && !p->GetSharedSource() && !p->GetDirectSource();
            return p && Get(next) &&
                   (share ? static_cast<CKObject *>(p->GetSharedSource()) : p->GetDirectSource()) ==
                       Get(next);
        };
        c->checks.push_back(expected);
        c->undo.emplace_back("bind", [=] {
            auto *p = Get<CKParameterIn>(slot);
            if (!p)
                return true;
            if (p->GetSharedSource() == Get(shared) && p->GetDirectSource() == Get(old))
                return true;
            if (!expected())
                return false;
            if (shared.Domain)
                return Get(shared) && p->ShareSourceWith(Get<CKParameterIn>(shared)) == CK_OK;
            return (!old.Domain || Get(old)) && p->SetDirectSource(Get<CKParameter>(old)) == CK_OK;
        });
        auto rc = share ? pin->ShareSourceWith(static_cast<CKParameterIn *>(source))
                        : pin->SetDirectSource(static_cast<CKParameter *>(source));
        return rc == CK_OK ? BML_OK : BML_ERROR_TYPE_MISMATCH;
    });
}
int Bind(Token key, CKParameterIn *pin, CKObject *source) {
    return source ? ChangeSource(key, pin, source) : BML_ERROR_INVALID_PARAMETER;
}

int Assign(Token k, CKObject *obj, GraphDetail::Value v) {
    return Guard([&] {
        auto *c = Current(k);
        if (!c || !obj)
            return BML_ERROR_INVALID_PARAMETER;
        if (obj->GetClassID() == CKCID_PARAMETERIN) {
            auto *in = static_cast<CKParameterIn *>(obj);
            auto *n = CKBehavior::Cast(in->GetOwner());
            if (!Allowed(*c, n))
                return BML_ERROR_ACCESS_DENIED;
            auto *holder = (n != Get<CKBehavior>(c->root) && n->GetParent()) ? n->GetParent() : n;
            auto *local = AppendParameter(k, holder, "",
                                          v.object ? in->GetGUID() : v.type, 0);
            if (!local)
                return BML_ERROR_FAIL;
            if (int rc = Write(static_cast<CKParameter *>(local), v))
                return rc;
            return Bind(k, in, local);
        }
        if (!CKIsChildClassOf(obj, CKCID_PARAMETER))
            return BML_ERROR_INVALID_PARAMETER;
        auto *p = static_cast<CKParameter *>(obj);
        auto *n = CKBehavior::Cast(p->GetOwner());
        if (!Mark(*c, n))
            return BML_ERROR_ACCESS_DENIED;
        auto ref = Save(p);
        if (std::any_of(c->locals.begin(), c->locals.end(), [&](Ref r) { return Get(r) == p; }))
            return Write(p, v);
        auto type = p->GetGUID();
        auto bytes = [](CKParameter *p) {
            auto *data = static_cast<const char *>(p->GetReadDataPtr(FALSE));
            return data && p->GetDataSize() > 0 ? std::vector<char>(data, data + p->GetDataSize())
                                                : std::vector<char>{};
        };
        auto before = bytes(p);
        auto after = std::make_shared<std::vector<char>>();
        c->undo.emplace_back("value", [=] {
            auto *live = Get<CKParameter>(ref);
            if (!live)
                return true;
            if (live->GetGUID() != type)
                return false;
            auto now = bytes(live);
            if (now == before)
                return true;
            if (now != *after)
                return false;
            return LocalWrite::Store(live, before.data(), int(before.size())) == CK_OK;
        });
        int rc = Write(p, v);
        *after = bytes(p);
        return rc;
    });
}
int Push(Token k, CKParameterOut *out, CKParameter *dest) {
    return Guard([&] {
        auto *c = Current(k);
        if (!c || !out || !dest || !Mark(*c, CKBehavior::Cast(out->GetOwner())))
            return BML_ERROR_INVALID_PARAMETER;
        for (int i = 0; i < out->GetDestinationCount(); ++i)
            if (out->GetDestination(i) == dest)
                return BML_ERROR_ALREADY_EXISTS;
        // A draft can complete a cycle through pushes already present in CK.
        std::set<CKParameter *> seen;
        std::vector<CKParameter *> pending{dest};
        while (!pending.empty()) {
            auto *p = pending.back();
            pending.pop_back();
            if (p == out)
                return BML_ERROR_INVALID_PARAMETER;
            if (!p || !seen.insert(p).second || !CKIsChildClassOf(p, CKCID_PARAMETEROUT))
                continue;
            auto *next = static_cast<CKParameterOut *>(p);
            for (int i = 0; i < next->GetDestinationCount(); ++i)
                pending.push_back(next->GetDestination(i));
        }
        auto a = Save(out), b = Save(dest);
        c->undo.emplace_back("destination", [=] {
            if (auto *p = Get<CKParameterOut>(a); p && Get(b))
                p->RemoveDestination(Get<CKParameter>(b));
            return true;
        });
        return out->AddDestination(dest) == CK_OK ? BML_OK : BML_ERROR_TYPE_MISMATCH;
    });
}
int Refresh(Token k, CKBehavior *n) {
    return Guard([&] {
        auto *c = Current(k);
        if (!c || !Mark(*c, n))
            return BML_ERROR_INVALID_PARAMETER;
        ++state.revisions[n];
        if (n->GetLocalParameterCount() && !Notify(n, CKM_BEHAVIORSETTINGSEDITED))
            return BML_ERROR_FAIL;
        return Notify(n) ? BML_OK : BML_ERROR_FAIL;
    });
}
bool Detach(CKBehavior *node, Token key) {
    auto it = state.hooks.find(node);
    if (it == state.hooks.end())
        return true;
    auto &placement = it->second;
    if (Get(placement.self) != node)
        return true;
    if (std::any_of(placement.listeners.begin(), placement.listeners.end(),
                    [&](auto &l) { return l.patch != key && l.callback.state; }))
        return true;
    auto *graph = node->GetParent();
    auto *original = Get<CKBehaviorLink>(placement.original);
    auto *tail = Get<CKBehaviorLink>(placement.tail);
    if (original) {
        if (original->GetOutBehaviorIO() != Get(placement.input))
            return false;
        auto *target = Get<CKBehaviorIO>(placement.target);
        if (!target || (tail && tail->GetOutBehaviorIO() != target) ||
            original->SetOutBehaviorIO(target) != CK_OK)
            return false;
        state.shims.erase(original);
        placement.original = {};
    }
    if (tail && !RemoveLink(graph, tail))
        return false;
    placement.tail = {};
    if (!RemoveNode(graph, node))
        return false;
    state.hooks.erase(node);
    return true;
}
template <bool passThrough> int Execute(const CKBehaviorContext &context);

CKBehavior *Hook(Token key, CKBehavior *graph, CKBehaviorLink *edge, CKBehaviorIO *port, const char *name,
                 unsigned inputs, unsigned outputs, Callback cb) {
    return Make<CKBehavior>([&]() -> CKBehavior * {
        auto *c = Current(key);
        if (!c || !cb.call || (!inputs && !cb.legacy) || inputs > 65535 || outputs > 65535)
            return nullptr;
        Edge e{};
        if (edge && !Endpoints(edge, &e))
            return nullptr;
        bool custom = !edge && !port;
        if (!custom)
            graph = Graph(edge ? e.from : port, true);
        if (!Mark(*c, graph))
            return nullptr;
        CKBehavior *node = Shim(edge) ? state.shims.at(edge) : nullptr;
        auto token = std::make_shared<Ref>();
        c->undo.emplace_back("hook", [=] {
            auto *n = Get<CKBehavior>(*token);
            return !n || Detach(n, key);
        });
        if (!node) {
            node = NewNode(graph, HOOKS_HOOKBLOCK_GUID);
            if (!node)
                return nullptr;
            *token = Save(node);
            auto &p = state.hooks[node];
            p.self = *token;
            p.graph = Save(graph);
            p.custom = custom;
            node->SetName(const_cast<char *>(name));
            // CK copies the execution function, but never the listener registry.
            // Taps and custom hooks stay silent without a live binding.
            if (!edge && !cb.legacy)
                node->SetFunction(Execute<false>);
            for (unsigned i = 0; i < inputs; ++i) {
                const auto portName = cb.legacy ? "In " + std::to_string(i) : std::string("In");
                if (!node->CreateInput(const_cast<char *>(portName.c_str())))
                    return nullptr;
            }
            for (unsigned i = 0; i < outputs; ++i) {
                const auto portName = cb.legacy ? "Out " + std::to_string(i) : std::string("Out");
                if (!node->CreateOutput(const_cast<char *>(portName.c_str())))
                    return nullptr;
            }
            if (edge) {
                auto *tail = Add(graph, node->GetOutput(0), e.to, 0);
                if (!tail)
                    return nullptr;
                p.tail = Save(tail);
                p.input = Save(node->GetInput(0));
                p.target = Save(e.to);
                if (edge->SetOutBehaviorIO(node->GetInput(0)) != CK_OK)
                    return nullptr;
                p.original = Save(edge);
                state.shims.emplace(edge, node);
            } else if (port) {
                auto *tap = Add(graph, port, node->GetInput(0), 0);
                if (!tap)
                    return nullptr;
                p.tail = Save(tap);
            }
        } else
            *token = Save(node);
        state.hooks.at(node).listeners.push_back({key, cb});
        return node;
    });
}
void Disable(Listener &listener) {
    listener.disabled = true;
    auto cb = std::exchange(listener.callback, {});
    if (cb.state && cb.release)
        cb.release(cb.state);
}
template <bool passThrough> int Execute(const CKBehaviorContext &context) {
    auto *node = context.Behavior;
    int legacyResult = CKBR_OK;
    const int rc = Guard([&] {
        std::vector<uint8_t> inputs(node->GetInputCount()), outputs(node->GetOutputCount());
        for (int i = 0; i < node->GetInputCount(); ++i) {
            inputs[i] = node->IsInputActive(i) != FALSE;
            node->ActivateInput(i, FALSE);
        }
        bool skip = !passThrough;
        auto it = state.hooks.find(node);
        if (it != state.hooks.end() && Get(it->second.self) == node && !state.current && !state.restoring) {
            auto &p = it->second;
            ++state.inFlight;
            state.activeRoots.push_back(Save(TopRoot(node)));
            struct Exit {
                ~Exit() {
                    state.activeRoots.pop_back();
                    --state.inFlight;
                }
            } exit;
            Execution call{node, context.DeltaTime, inputs.data(), p.custom ? outputs.data() : nullptr,
                           passThrough ? &skip : nullptr, &context};
            for (auto &item : p.listeners) {
                auto entry = state.changes.find(item.patch);
                if (item.disabled || !item.callback.state || entry == state.changes.end())
                    continue;
                auto &change = entry->second;
                if (!change.published || change.closing)
                    continue;
                bool invoked = false;
                auto invoke = [&] {
                    invoked = true;
                    return item.callback.call(item.callback.state, &call);
                };
                int result = SystemOwner(change.owner)
                                 ? invoke()
                                 : Runtime::Invoke(change.owner, Runtime::Access::Callback, invoke);
                if (invoked && item.callback.legacy && !result) {
                    legacyResult = call.legacyResult;
                    skip = true; // The adapter selected the complete output set.
                }
                if (invoked && result) {
                    item.disabled = true;
                    state.pending = true;
                    if (p.custom)
                        std::fill(outputs.begin(), outputs.end(), 0);
                    Report("hook callback disabled", item.patch);
                }
            }
        }
        if (!skip)
            std::fill(outputs.begin(), outputs.end(), 1);
        // Reentry has already written its own selection to the same CK node.
        // Publish the entire outer frame, including outputs it did not select.
        for (int i = 0; i < int(outputs.size()); ++i)
            node->ActivateOutput(i, outputs[i] != 0);
        return BML_OK;
    });
    if (rc && passThrough)
        for (int i = 0; i < node->GetOutputCount(); ++i)
            node->ActivateOutput(i);
    return legacyResult;
}
CKERROR Prototype(CKBehaviorPrototype **out) {
    auto *p = CreateCKBehaviorPrototype("HookBlock");
    if (!p)
        return CKERR_OUTOFMEMORY;
    p->DeclareLocalParameter("Callback Binding", CKPGUID_POINTER);
    p->DeclareLocalParameter("Argument", CKPGUID_POINTER);
    p->DeclareLocalParameter("Auto Activate Outputs", CKPGUID_BOOL);
    p->SetBehaviorFlags(
        static_cast<CK_BEHAVIOR_FLAGS>(CKBEHAVIOR_VARIABLEINPUTS | CKBEHAVIOR_VARIABLEOUTPUTS));
    p->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    p->SetFunction(Execute<true>);
    *out = p;
    return CK_OK;
}
bool Restore(Token k) {
    auto it = state.changes.find(k);
    if (it == state.changes.end())
        return true;
    auto &c = it->second;
    c.closing = true;
    if (state.restoring || state.current || InFlightRoot(Get<CKBehavior>(c.root))) {
        state.pending = true;
        return false;
    }
    state.restoring = true;
    struct Exit {
        ~Exit() { state.restoring = false; }
    } exit;
    for (auto &[_, p] : state.hooks) {
        for (auto &listener : p.listeners)
            if (listener.patch == k)
                Disable(listener);
        std::erase_if(p.listeners, [&](const Listener &l) { return l.patch == k; });
    }
    // CK may have destroyed a dynamic script before the next lifecycle safe point.
    // A dead graph has no topology to restore. Never follow its former links.
    if (!Get(c.root)) {
        for (auto ref : c.links)
            DestroyOrphanLink(ref);
        std::erase_if(state.redirects, [k](const auto &entry) { return entry.second == k; });
        state.changes.erase(it);
        return true;
    }
    bool ok = true;
    while (!c.undo.empty()) {
        const auto &undo = c.undo.back();
        if (Guard([&] { return undo.apply() ? BML_OK : BML_ERROR_BUSY; })) {
            if (Host()->GetLogger())
                Host()->GetLogger()->Error("Behavior patch %llu: cannot restore %s",
                    static_cast<unsigned long long>(k), undo.operation);
            ok = false;
            break;
        }
        c.undo.pop_back();
    }
    if (ok) {
        for (auto ref : c.changed)
            if (auto *n = Get<CKBehavior>(ref); n && !Notify(n))
                ok = false;
    }
    if (ok)
        state.changes.erase(it);
    else
        state.pending = true;
    return ok;
}
void Retry() {
    if (state.inFlight || state.restoring || state.current)
        return;
    state.pending = false;
    std::vector<Token> waiting;
    for (auto &[k, c] : state.changes)
        if (c.closing)
            waiting.push_back(k);
    for (auto k : waiting)
        Restore(k);
    for (auto &[_, p] : state.hooks)
        for (auto &l : p.listeners)
            if (l.disabled && l.callback.state)
                Disable(l);
    std::erase_if(state.shims, [](auto &pair) { return !Shim(pair.first); });
    std::erase_if(state.hooks, [](auto &pair) {
        if (Get(pair.second.self) == pair.first)
            return false;
        if (!Get(pair.second.graph))
            DestroyOrphanLink(pair.second.tail);
        return true;
    });
}
int Open(Token who, CKBehavior *graph, Token *key) {
    return Guard([&] {
        if (auto rc = Access(who))
            return rc;
        if (!graph || !key || graph->GetCKContext() != World())
            return BML_ERROR_INVALID_PARAMETER;
        if (state.current || state.restoring || InFlightRoot(graph))
            return BML_ERROR_BUSY;
        if (!SystemOwner(who) && state.loading && !Inside(graph, state.loading))
            return BML_ERROR_BUSY;
        auto ref = Save(graph);
        if (!ref.Domain)
            return BML_ERROR_OBJECT_INVALID;
        *key = ++state.sequence;
        state.changes.emplace(*key, Change{who, ref});
        state.current = *key;
        return BML_OK;
    });
}
int Finish(Token who, Token key, int result) {
    auto *c = Current(key);
    if (!c || c->owner != who)
        return BML_ERROR_INVALID_HANDLE;
    if (!result)
        result = Guard([&] {
            // Notify affected blocks first, then validate every relation after
            // dynamic IO callbacks have finished rebuilding their ports.
            for (auto ref : c->changed)
                if (ref.Slot != c->root.Slot && !Notify(Get<CKBehavior>(ref)))
                    return BML_ERROR_FAIL;
            if (!Notify(Get<CKBehavior>(c->root)))
                return BML_ERROR_FAIL;
            for (auto &check : c->checks)
                if (!check())
                    return BML_ERROR_OBJECT_INVALID;
            return BML_OK;
        });
    state.current = 0;
    if (result) {
        Restore(key);
    } else {
        c->published = true;
        c->checks.clear();
    }
    return result;
}
int Close(Token who, Token key) {
    return Guard([&] {
        if (!Host() || !Host()->IsMainThread())
            return BML_ERROR_WRONG_THREAD;
        auto found = state.changes.find(key);
        if (found == state.changes.end())
            return BML_OK;
        if (found->second.owner != who)
            return BML_ERROR_ACCESS_DENIED;
        if (!SystemOwner(who) && Runtime::Bound())
            if (int rc = Runtime::CheckAccess(who, Runtime::Access::Release))
                return rc;
        if (!Restore(key))
            return BML_ERROR_BUSY;
        Retry();
        return BML_OK;
    });
}
int Activate(Token h, CKBehavior *n, CKBehaviorIO *io, Activation mode, bool reset) {
    if (int rc = Access(h))
        return rc;
    if (state.current || state.restoring)
        return BML_ERROR_BUSY;
    if (!n || n->GetCKContext() != World())
        return BML_ERROR_INVALID_PARAMETER;
    if (reset) {
        auto *scene = World()->GetCurrentScene();
        if (!scene || !(n->GetType() & CKBEHAVIORTYPE_SCRIPT))
            return BML_ERROR_INVALID_PARAMETER;
        scene->Activate(n, TRUE);
        return BML_OK;
    }
    if (!io || io->GetOwner() != n || io->GetType() != CK_BEHAVIORIO_IN)
        return BML_ERROR_INVALID_PARAMETER;
    int index = n->GetInputPosition(io);
    if (index < 0 || (mode == Activation::WithParent && !n->GetParent()))
        return BML_ERROR_INVALID_PARAMETER;
    if (mode == Activation::WithParent)
        n->GetParent()->Activate(TRUE);
    if (mode != Activation::InputOnly)
        n->Activate(TRUE);
    n->ActivateInput(index, TRUE);
    return BML_OK;
}

} // namespace
void GraphDetail::RequestClose(uint64_t who, uint64_t key) noexcept {
    auto found = state.changes.find(key);
    if (found == state.changes.end() || found->second.owner != who)
        return;
    found->second.closing = true;
    state.pending = true;
}

bool GraphDetail::OwnsSubgraph(uint64_t key, CKBehavior *node) {
    auto it = state.changes.find(key);
    return it != state.changes.end() && AdoptedBy(it->second, node);
}

// The undo log can outlive a failed commit or an unloaded Mod. No new
// access to its storage is allowed until CK has actually detached it.
bool GraphDetail::RetiringLocal(CKParameter *storage) {
    for (const auto &[_, change] : state.changes) {
        if (!change.closing)
            continue;
        for (auto ref : change.locals)
            if (Get(ref) == storage)
                return true;
        if (AdoptedBy(change, CKBehavior::Cast(storage->GetOwner())))
            return true;
    }
    return false;
}

bool GraphDetail::InFlight(CKBehavior *root) {
    return InFlightRoot(root);
}

CKBehavior *GraphDetail::Loading() noexcept {
    return state.loading;
}

bool GraphDetail::Blocked(CKBehavior *root) {
    if (state.current || state.restoring)
        return true;
    if (!root)
        return state.inFlight != 0;
    if (InFlightRoot(root))
        return true;
    for (auto &[_, c] : state.changes)
        if (c.closing && Get(c.root) == root)
            return true;
    return false;
}
// Removing a push must preserve the original propagation order on undo.
int GraphDetail::DisconnectStorage(uint64_t key, CKParameterOut *source, CKParameter *target) {
    auto *c = Current(key);
    if (!c || !source || !target || !Mark(*c, CKBehavior::Cast(source->GetOwner())))
        return BML_ERROR_INVALID_PARAMETER;
    std::vector<Ref> before;
    bool found = false;
    for (int i = 0; i < source->GetDestinationCount(); ++i) {
        auto *p = source->GetDestination(i);
        found |= p == target;
        before.push_back(Save(p));
    }
    if (!found)
        return BML_OK;
    auto a = Save(source), b = Save(target);
    auto after = std::make_shared<std::vector<Ref>>();
    after->reserve(before.size());
    c->undo.emplace_back("disconnected destination", [=] {
        auto *src = Get<CKParameterOut>(a);
        auto *dest = Get<CKParameter>(b);
        if (!src || !dest)
            return true;
        if (src->GetDestinationCount() != int(after->size()))
            return false;
        for (int i = 0; i < int(after->size()); ++i)
            if (!Get((*after)[i]) || src->GetDestination(i) != Get((*after)[i]))
                return false;
        if (src->AddDestination(dest) != CK_OK)
            return false;
        LocalWrite::Order(src, before);
        return true;
    });
    source->RemoveDestination(target);
    for (int i = 0; i < source->GetDestinationCount(); ++i)
        after->push_back(Save(source->GetDestination(i)));
    return BML_OK;
}
int GraphDetail::DisconnectInput(uint64_t key, CKParameterIn *input) {
    return ChangeSource(key, input, nullptr);
}
int GraphDetail::Adopt(uint64_t key, CKBehavior *parent, CKBehavior *node, std::shared_ptr<void> storage) {
    auto *c = Current(key);
    if (!c || !node || !Mark(*c, parent))
        return BML_ERROR_INVALID_HANDLE;
    auto root = Save(parent), id = Save(node);
    if (!root.Domain || !id.Domain)
        return BML_ERROR_OBJECT_INVALID;
    c->adopted.push_back(id);
    // Retain the detached tree and all its input literals until safe removal.
    c->undo.emplace_back("adopted node", [root, id, storage = std::move(storage)] {
        auto *g = Get<CKBehavior>(root), *n = Get<CKBehavior>(id);
        if (!n || !g) return true;
        if (n->GetParent() != g) return false;
        for (int i = 0; i < g->GetSubBehaviorLinkCount(); ++i) {
            auto *l = g->GetSubBehaviorLink(i);
            for (auto *io : {l->GetInBehaviorIO(), l->GetOutBehaviorIO()})
                if (io && io->GetOwner() == n) return false;
        }
        return g->RemoveSubBehavior(n) == n;
    });
    if (GraphDetail::AddChild(parent, node) != CK_OK) {
        c->undo.pop_back();
        return BML_ERROR_INVALID_PARAMETER;
    }
    return Mark(*c, node) ? BML_OK : BML_ERROR_FAIL;
}

bool GraphRuntime::FinishUnmanaged(Token owner, Token key, CKBehavior *node) {
    if (Finish(owner, key, node ? BML_OK : BML_ERROR_FAIL))
        return false;
    // ExecuteBB transfers the mutable node and its literals to CK. The Loader
    // must never undo later edits made by the caller. Only a hook needs a
    // registration, and that registration ends when its own node is deleted.
    auto hook = state.hooks.find(node);
    if (hook == state.hooks.end())
        state.changes.erase(key);
    else
        state.changes.at(key) = Change{owner, hook->second.self, false, true};
    return true;
}

const GraphOperations *GraphRuntime::Api() noexcept {
    static const GraphOperations api{[](CKBehavior *n) -> Token {
                                         auto i = state.revisions.find(n);
                                         return i == state.revisions.end() ? 0 : i->second;
                                     },
                                     Visible,
                                     Endpoints,
                                     Activate,
                                     Open,
                                     Finish,
                                     Close,
                                     [](Token h, Token k) {
                                         auto it = state.changes.find(k);
                                         return it != state.changes.end() &&
                                                it->second.owner == h && it->second.published &&
                                                !it->second.closing && Get(it->second.root);
                                     },
                                     Create,
                                     AppendIO,
                                     AppendParameter,
                                     Assign,
                                     Bind,
                                     Push,
                                     Refresh,
                                     AddLink,
                                     Redirect,
                                     Hook};
    return &api;
}
BehaviorService GraphRuntime::System(CKContext *ck) {
    return BehaviorService(Context(Host() && World() == ck ? Host()->LoaderContextHandle() : 0));
}
GraphRuntime::Window::Window(CKBehavior *n) : previous(std::exchange(state.loading, n)) {}
GraphRuntime::Window::~Window() {
    state.loading = previous;
}
bool GraphRuntime::Editing() noexcept {
    return state.current || state.restoring;
}
void GraphRuntime::Register(XObjectDeclarationArray *registry) {
    auto *decl = CreateCKObjectDeclaration("HookBlock");
    if (!decl)
        return;
    decl->SetDescription("Behavior hook");
    decl->SetCategory("Hook");
    decl->SetType(CKDLL_BEHAVIORPROTOTYPE);
    decl->SetGuid(HOOKS_HOOKBLOCK_GUID);
    decl->SetAuthorGuid(CKGUID(0x3a086b4d, 0x2f4a4f01));
    decl->SetAuthorName("doyaGu");
    decl->SetVersion(0x00010000);
    decl->SetCreationFunction(Prototype);
    decl->SetCompatibleClassId(CKCID_BEOBJECT);
    CKStoreDeclaration(registry, decl);
}
void GraphRuntime::Drain() {
    if (state.pending)
        Retry();
    NamedBlocks::Process(World());
}
int GraphRuntime::Retire(Token h) {
    if (state.inFlight || state.current || state.restoring || !BehaviorRuntime::CanEditNow())
        return BML_ERROR_BUSY;
    BehaviorRuntime::Retire(h);
    NamedBlocks::Retire(h);
    for (auto &[_, c] : state.changes)
        if (c.owner == h)
            c.closing = true;
    Retry();
    return BML_OK;
}
void GraphRuntime::Deleted(const CK_ID *ids, int count) {
    if (!ids || count <= 0)
        return;
    NamedBlocks::ObjectsToBeDeleted(World(), ids, count);
    for (int i = 0; i < count; ++i) {
        BehaviorRuntime::Deleted(ids[i]);
        auto *obj = World()->GetObject(ids[i]);
        if (!obj)
            continue;
        if (obj->GetClassID() == CKCID_BEHAVIOR) {
            auto *node = static_cast<CKBehavior *>(obj);
            state.revisions.erase(node);
            for (auto &[_, c] : state.changes)
                if (c.root.Slot == ids[i]) {
                    c.closing = true;
                    state.pending = true;
                }
            auto it = state.hooks.find(node);
            if (it != state.hooks.end()) {
                for (auto &l : it->second.listeners)
                    l.disabled = true;
                state.pending = true;
            }
        }
    }
}
void GraphRuntime::Reset() {
    BehaviorRuntime::Retire(0);
    NamedBlocks::Reset(World());
    for (auto &[_, c] : state.changes)
        c.closing = true;
    Retry();
    if (state.inFlight || state.current || state.restoring)
        return;
    auto sequence = state.sequence;
    state = GraphState{};
    state.sequence = sequence;
}
} // namespace BML
