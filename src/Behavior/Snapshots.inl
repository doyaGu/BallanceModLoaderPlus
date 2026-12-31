// Capture topology and source identities, never runtime values or activation flags.
Layout SampleNode(CKBehavior *n) {
    Layout a{n,
             n->GetParent(),
             n->GetOwner(),
             Utf8(n->GetName()),
             n->GetPrototypeGuid(),
             GraphRuntime::Api()->Revision(n)};
    auto add = [&](unsigned kind, CKObject *o, CKGUID type = CKGUID(0, 0)) -> Socket & {
        return a.ports[kind].emplace_back(Socket{o, Utf8(o->GetName()), type});
    };
    for (int i = 0; i < n->GetInputCount(); ++i)
        add(BML_BEHAVIOR_IN, n->GetInput(i));
    for (int i = 0; i < n->GetOutputCount(); ++i)
        add(BML_BEHAVIOR_OUT, n->GetOutput(i));
    auto input = [&](unsigned kind, CKParameterIn *p) {
        add(kind, p, p->GetGUID()).sources = {p->GetSharedSource(), p->GetDirectSource(),
                                              p->GetRealSource()};
    };
    for (int i = 0; i < n->GetInputParameterCount(); ++i)
        input(BML_BEHAVIOR_PIN, n->GetInputParameter(i));
    if (n->IsUsingTarget())
        input(BML_BEHAVIOR_TARGET, n->GetTargetParameter());
    for (int i = 0; i < n->GetOutputParameterCount(); ++i) {
        auto *out = n->GetOutputParameter(i);
        auto &slot = add(BML_BEHAVIOR_POUT, out, out->GetGUID());
        for (int j = 0; j < out->GetDestinationCount(); ++j)
            slot.sources.emplace_back(out->GetDestination(j));
    }
    for (int i = 0; i < n->GetLocalParameterCount(); ++i) {
        auto *q = n->GetLocalParameter(i);
        add(BML_BEHAVIOR_LOCAL, q, q->GetGUID());
    }
    return a;
}

std::shared_ptr<const Picture> Sample(CKBehavior *g, uint32_t view) {
    if (!g || g->IsUsingFunction() || g->IsToBeDeleted())
        return {};
    auto p = std::make_shared<Picture>();
    p->view = view;
    std::map<CKBehaviorIO *, Address> io;
    auto append = [&](CKBehavior *n) {
        size_t index = p->nodes.size();
        auto &a = p->nodes.emplace_back(SampleNode(n));
        for (unsigned kind : {BML_BEHAVIOR_IN, BML_BEHAVIOR_OUT}) {
            unsigned j = 0;
            for (auto &s : a.ports[kind])
                io.emplace(s.object.Get<CKBehaviorIO>(),
                           Address{index, kind, Selector(BML_BehaviorIndex(j++))});
        }
    };
    append(g);
    for (int i = 0; i < g->GetSubBehaviorCount(); ++i) {
        auto *n = g->GetSubBehavior(i);
        if (view || GraphRuntime::Api()->Visible(n))
            append(n);
    }
    for (int i = 0; i < g->GetSubBehaviorLinkCount(); ++i) {
        auto *l = g->GetSubBehaviorLink(i);
        GraphDetail::Edge e{l->GetInBehaviorIO(), l->GetOutBehaviorIO()};
        if (!view && !GraphRuntime::Api()->Endpoints(l, &e))
            continue;
        if (!io.contains(e.from) || !io.contains(e.to))
            return {};
        p->links.push_back({io.at(e.from), io.at(e.to), l->GetInitialActivationDelay()});
        p->identities.emplace_back(l);
    }
    return p;
}

bool Matches(const Picture &p) {
    auto now = Sample(p.nodes[0].node.Get<CKBehavior>(), p.view);
    return now && *now == p;
}

std::shared_ptr<const Picture> Rebase(const Picture &origin, const Picture &current) {
    if (origin.view != current.view || origin.links != current.links ||
        origin.identities != current.identities || origin.nodes.size() != current.nodes.size())
        return {};
    auto updated = std::make_shared<Picture>(origin);
    for (size_t i = 0; i < updated->nodes.size(); ++i) {
        updated->nodes[i].revision = current.nodes[i].revision;
        if (updated->nodes[i] != current.nodes[i])
            return {};
    }
    return updated;
}

template <class T> bool Lookup(ContextId ctx, Id id, T &out) {
    return Visit<T>(ctx, id, [&](const T &v) {
               out = v;
               return BML_OK;
           }) == BML_OK;
}

template <class F> int Query(ContextId ctx, Id id, Id *out, F fn) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return Access(ctx, [&]() -> int {
        View v;
        if (!ctx || !Lookup(ctx, id, v))
            return BML_ERROR_INVALID_HANDLE;
        return fn(v);
    });
}

int BML_CDECL Inspect(ContextId ctx, Ref script, uint32_t mode, Id *out) {
    if (!out || mode > BML_BEHAVIOR_PHYSICAL)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return NamedBlocks::Run(
        ctx,
        [&](ModContext &host, bool) {
            DrainIfReady();
            auto *root = CKBehavior::Cast(host.ObjectRefs().Resolve(script));
            if (!root)
                return BML_ERROR_OBJECT_INVALID;
            auto p = Sample(root, mode);
            return p ? Store(ctx, View{p}, out) : BML_ERROR_TYPE_MISMATCH;
        },
        Runtime::Access::Inspect);
}

int BML_CDECL InspectChild(ContextId ctx, Id id, Id *out) {
    return Query(ctx, id, out, [&](View &v) {
        if (v.role != Role::Node)
            return BML_ERROR_INVALID_HANDLE;
        auto &a = v.image->nodes[v.address.node];
        auto *n = a.node.Get<CKBehavior>();
        if (!n || SampleNode(n) != a)
            return BML_ERROR_OBJECT_INVALID;
        return Inspect(ctx, a.node, v.image->view, out);
    });
}

int BML_CDECL ReadName(ContextId ctx, Id id, char *text, size_t *bytes) {
    if (!bytes)
        return BML_ERROR_INVALID_PARAMETER;
    return Access(ctx, [&] {
        return Visit<View>(ctx, id, [&](const View &v) {
            if (v.role == Role::List || v.role == Role::Link)
                return BML_ERROR_INVALID_HANDLE;
            auto &a = v.address;
            auto &n = v.image->nodes[a.node];
            auto &s = v.role == Role::Port ? n.ports[a.kind][a.key.index].name : n.name;
            const auto capacity = text ? *bytes : 0;
            *bytes = s.size() + 1;
            if (text && capacity < *bytes)
                return BML_ERROR_BUFFER_TOO_SMALL;
            if (text)
                std::memcpy(text, s.c_str(), *bytes);
            return BML_OK;
        });
    });
}

int ReadCollection(ContextId ctx, Id id, uint32_t kind, size_t *count, size_t i, Id *out) {
    if (count)
        *count = 0;
    if (out)
        *out = 0;
    return Access(ctx, [&] {
        View v;
        if (!Lookup(ctx, id, v))
            return BML_ERROR_INVALID_HANDLE;
        bool list = v.role == Role::List;
        if (list ? (kind != BML_BEHAVIOR_MATCHES && kind != BML_BEHAVIOR_NODES)
                 : (v.role != Role::Root || kind > BML_BEHAVIOR_LINKS))
            return BML_ERROR_INVALID_PARAMETER;
        bool link = kind == BML_BEHAVIOR_LINKS;
        auto size = list   ? v.matches.size()
                    : link ? v.image->links.size()
                           : v.image->nodes.size() - 1;
        if (count) {
            *count = size;
            return BML_OK;
        }
        if (i >= size)
            return BML_ERROR_NOT_FOUND;
        return Store(ctx,
                     View{v.image,
                          link ? Role::Link : Role::Node,
                          {list   ? v.matches[i]
                           : link ? i
                                  : i + 1}},
                     out);
    });
}

int ViewLink(ContextId ctx, Id id, Id *from, Id *to, int32_t *delay) {
    return Access(ctx, [&] {
        View v;
        if (!Lookup(ctx, id, v) || v.role != Role::Link) {
            std::lock_guard lock(mutex);
            auto *s = LiveSymbol(id, ctx);
            if (!s || s->role != Role::Link)
                return BML_ERROR_INVALID_HANDLE;
            auto &e = Draft(s->graph, ctx)->links[s->address.node];
            *delay = e.delay;
            if (int rc = Publish(s->graph, Role::Port, e.from, from))
                return rc;
            return Publish(s->graph, Role::Port, e.to, to);
        }
        auto &e = v.image->links[v.address.node];
        *delay = e.delay;
        if (int rc = Store(ctx, View{v.image, Role::Port, e.from}, from))
            return rc;
        return Store(ctx, View{v.image, Role::Port, e.to}, to);
    });
}

template <int mode>
int BML_CDECL Find(ContextId ctx, Id id, const char *name, const Guid *guid, Id *out) {
    return Query(ctx, id, out, [&](View &v) {
        if (v.role != Role::Root)
            return BML_ERROR_INVALID_HANDLE;
        if (name && !utils::IsValidUtf8(name))
            return BML_ERROR_INVALID_PARAMETER;
        v.role = Role::List;
        for (size_t i = 1; i < v.image->nodes.size(); ++i) {
            auto &node = v.image->nodes[i];
            if ((name && name != node.name) || (guid && Type(*guid) != node.prototype))
                continue;
            if (mode == 1 && !v.matches.empty())
                return BML_ERROR_AMBIGUOUS;
            v.matches.push_back(i);
            if (mode == 0)
                break;
        }
        if (mode == 2)
            return Store(ctx, std::move(v), out);
        if (v.matches.empty())
            return BML_ERROR_NOT_FOUND;
        return Store(ctx, View{v.image, Role::Node, {v.matches.front()}}, out);
    });
}

// CK graph connection order, independent of port numbering and node priority.
template <bool next, bool link, bool chain = false>
int BML_CDECL Adjacent(ContextId ctx, Id id, const char *filter, Id *out) {
    return Query(ctx, id, out, [&](View &v) {
        if (v.role != Role::Root && v.role != Role::Node && v.role != Role::Port)
            return BML_ERROR_INVALID_HANDLE;
        if (filter && !utils::IsValidUtf8(filter))
            return BML_ERROR_INVALID_PARAMETER;
        if (v.role == Role::Port && v.address.kind > BML_BEHAVIOR_OUT)
            return BML_ERROR_INVALID_PARAMETER;
        std::set<size_t> seen;
        while (seen.insert(v.address.node).second) {
            size_t found = SIZE_MAX;
            for (size_t i = 0; i < v.image->links.size(); ++i) {
                auto &e = v.image->links[i];
                auto &a = next ? e.from : e.to;
                auto &other = next ? e.to : e.from;
                if (a.node != v.address.node || (v.role == Role::Port && !(a == v.address)))
                    continue;
                if (filter && *filter && filter != v.image->nodes[other.node].name)
                    continue;
                if (!chain && !link && !other.node)
                    continue;
                if (!chain)
                    return Store(
                        ctx, View{v.image, link ? Role::Link : Role::Node, {link ? i : other.node}},
                        out);
                if (found != SIZE_MAX)
                    return BML_ERROR_AMBIGUOUS;
                found = other.node;
            }
            if (!chain)
                return BML_ERROR_NOT_FOUND;
            if (!found || found == SIZE_MAX) {
                // A root port without a child path has no last child.
                if (!v.address.node)
                    return BML_ERROR_NOT_FOUND;
                return Store(ctx, View{v.image, Role::Node, {v.address.node}}, out);
            }
            v.address = {found};
            v.role = Role::Node;
        }
        return BML_ERROR_INVALID_PARAMETER;
    });
}

int BML_CDECL FindEndOfChain(ContextId ctx, Id id, Id *out) {
    return Adjacent<true, false, true>(ctx, id, nullptr, out);
}

int BML_CDECL BeginEdit(ContextId ctx, Id id, Id *out) {
    return Query(ctx, id, out, [&](View &v) {
        if (v.role != Role::Root)
            return BML_ERROR_INVALID_HANDLE;
        if (v.image->view)
            return BML_ERROR_ACCESS_DENIED;
        Description d;
        auto &g = *(d.graph = std::make_shared<GraphData>());
        g.base = v.image;
        g.nodes.resize(g.base->nodes.size() - 1);
        g.revisions.resize(g.nodes.size());
        g.links = g.base->links;
        for (unsigned k = 0; k <= BML_BEHAVIOR_LOCAL; ++k)
            for (auto &port : g.base->nodes[0].ports[k])
                g.ports[k].push_back({port.name});
        return Store(ctx, std::move(d), out);
    });
}

// Storage references preserve the original endpoint and the actual CK parameter
// identity. Never follow a new binding through a previously acquired reference.
CKParameter *Related(const Live &r) {
    auto &slot = r.layout.ports[r.kind][r.index];
    size_t at = r.kind == BML_BEHAVIOR_POUT ? r.destination
                                            : (r.relation == BML_BEHAVIOR_DIRECT_SOURCE ? 1u : 2u);
    return at < slot.sources.size() ? slot.sources[at].Get<CKParameter>() : nullptr;
}

bool Current(const Live &r) {
    if (r.managed && r.installation.expired())
        return false;
    auto *n = r.layout.node.Get<CKBehavior>();
    if (!n || n->IsToBeDeleted() || SampleNode(n) != r.layout)
        return false;
    if (!r.storage.Domain)
        return true;
    auto *p = r.storage.Get<CKParameter>();
    return p && !p->IsToBeDeleted() && p == Related(r);
}

int BML_CDECL MakeRef(ContextId ctx, Id id, Id *out) {
    return Query(ctx, id, out, [&](View &v) {
        if (v.role != Role::Root && v.role != Role::Node && v.role != Role::Port)
            return BML_ERROR_INVALID_HANDLE;
        if (v.image->view)
            return BML_ERROR_ACCESS_DENIED;
        DrainIfReady();
        Live r{v.image->nodes[v.address.node]};
        if (!Current(r))
            return BML_ERROR_OBJECT_INVALID;
        if (v.role == Role::Port) {
            r.kind = v.address.kind;
            r.index = int(v.address.key.index);
        }
        return Store(ctx, std::move(r), out);
    });
}

// Permissions follow the CK object generation, including nested graph
// locals. They survive deferred close until the actual graph is detached.
struct LocalPermissions {
    std::vector<std::pair<Object, uint32_t>> entries;

    void Capture(const Prepared &p) {
        if (!p.graph)
            return;
        auto &locals = p.graph->ports[BML_BEHAVIOR_LOCAL];
        for (size_t i = 0; i < locals.size(); ++i)
            entries.emplace_back(p.block.bb->GetLocalParameter(int(i)), locals[i].access);
        for (auto &child : p.children)
            Capture(*child);
    }

    std::optional<uint32_t> Find(CKParameter *storage) const {
        for (auto &[slot, access] : entries)
            if (slot.Get() == storage)
                return access;
        return {};
    }
};

uint32_t StorageAccess(CKParameter *storage, uint32_t fallback = BML_BEHAVIOR_READ_WRITE);

int BML_CDECL DataSource(ContextId ctx, Id id, uint32_t relation, uint32_t index, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    if (relation > BML_BEHAVIOR_DESTINATION || (relation != BML_BEHAVIOR_DESTINATION && index))
        return BML_ERROR_INVALID_PARAMETER;
    return NamedBlocks::Run(
        ctx,
        [&](ModContext &, bool) -> int {
            Live port;
            if (!Lookup(ctx, id, port)) {
                View view;
                if (!Lookup(ctx, id, view) || view.role != Role::Port)
                    return BML_ERROR_INVALID_HANDLE;
                if (view.image->view)
                    return BML_ERROR_ACCESS_DENIED;
                port.layout = view.image->nodes[view.address.node];
                port.kind = view.address.kind;
                port.index = int(view.address.key.index);
            }
            DrainIfReady();
            if (!Current(port) || port.storage.Domain)
                return BML_ERROR_INVALID_HANDLE;
            if (relation == BML_BEHAVIOR_DESTINATION ? port.kind != BML_BEHAVIOR_POUT
                                                     : !InputPort(port.kind))
                return BML_ERROR_TYPE_MISMATCH;
            port.relation = relation;
            port.destination = index;
            auto *storage = Related(port);
            if (!storage || storage->IsToBeDeleted())
                return BML_ERROR_NOT_FOUND;
            if (StorageAccess(storage) == BML_BEHAVIOR_PRIVATE)
                return BML_ERROR_ACCESS_DENIED;
            port.storage = Object(storage);
            return Store(ctx, std::move(port), out);
        },
        Runtime::Access::Inspect);
}

int ScenePort(ContextId ctx, Id parent, uint32_t kind, Key key, Id *out) {
    if (kind > BML_BEHAVIOR_TARGET)
        return BML_ERROR_INVALID_PARAMETER;
    View v;
    Live live;
    bool ref = Lookup(ctx, parent, live);
    if (ref) {
        if (live.kind != UINT32_MAX || !Current(live))
            return BML_ERROR_INVALID_HANDLE;
    } else if (!Lookup(ctx, parent, v))
        return DraftPort(parent, kind, key, out, ctx);
    else if (v.role != Role::Root && v.role != Role::Node)
        return BML_ERROR_INVALID_HANDLE;
    auto &n = ref ? live.layout : v.image->nodes[v.address.node];
    auto &ports = n.ports[kind];
    size_t i = 0;
    if (int rc = Selector(key).Find(
            ports.size(), [&](size_t j) -> const auto & { return ports[j].name; }, i))
        return rc;
    if (!ref)
        return Store(ctx,
                     View{v.image,
                          Role::Port,
                          {v.address.node, kind, Selector(BML_BehaviorIndex(uint32_t(i)))}},
                     out);
    live.kind = kind;
    live.index = int(i);
    return Store(ctx, std::move(live), out);
}

int Play(ContextId ctx, Id id, Key input, uint32_t mode, bool reset) {
    return NamedBlocks::Run(ctx, [&](ModContext &, bool) {
        Live r;
        if (!Lookup(ctx, id, r) || r.kind != UINT32_MAX || !Current(r))
            return BML_ERROR_INVALID_HANDLE;
        auto *node = r.layout.node.Get<CKBehavior>();
        int at{};
        if (!reset)
            if (int rc = LocatePort(node, BML_BEHAVIOR_IN, Selector(input), at))
                return rc;
        return GraphRuntime::Api()->Activate(ctx, node, reset ? nullptr : node->GetInput(at),
                                             static_cast<Activation>(mode), reset);
    });
}

int BML_CDECL ActivateSceneReset(ContextId ctx, Id node) {
    return Play(ctx, node, {}, 0, true);
}

int LiveValue(ModContext &host, ContextId ctx, const Live &r, Value &value, bool write) {
    if (!Current(r) || r.kind == UINT32_MAX || r.kind <= BML_BEHAVIOR_OUT)
        return BML_ERROR_INVALID_HANDLE;
    auto rights = r.installation.lock();
    auto *obj = r.layout.ports[r.kind][r.index].object.Get();
    CKParameter *p = nullptr;
    CKParameterIn *input = nullptr;
    const bool system = host.IsLoaderOwnerActive() && ctx == host.LoaderContextHandle();
    if (r.storage.Domain) {
        p = r.storage.Get<CKParameter>();
        if (StorageAccess(p) < (write ? BML_BEHAVIOR_READ_WRITE : BML_BEHAVIOR_READ_ONLY))
            return BML_ERROR_ACCESS_DENIED;
    } else if (InputPort(r.kind)) {
        input = static_cast<CKParameterIn *>(obj);
        p = input->GetRealSource();
        if (write && (!rights || !rights->Owns(input, p) || input->GetSharedSource() ||
                      !p || p->GetClassID() != CKCID_PARAMETERLOCAL))
            return BML_ERROR_ACCESS_DENIED;
    } else {
        p = static_cast<CKParameter *>(obj);
        if (r.kind == BML_BEHAVIOR_LOCAL) {
            auto fallback = system ? BML_BEHAVIOR_READ_WRITE : BML_BEHAVIOR_PRIVATE;
            if (StorageAccess(p, fallback) < (write ? BML_BEHAVIOR_READ_WRITE : BML_BEHAVIOR_READ_ONLY))
                return BML_ERROR_ACCESS_DENIED;
        } else if (write)
            return BML_ERROR_ACCESS_DENIED;
    }
    if (!write)
        return ReadParameter(host, p, value, input);
    if (!r.storage.Domain && r.kind == BML_BEHAVIOR_TARGET) {
        if (value.type != CKPGUID_OBJECT || !Resolve(host, value.As<Ref>()))
            return BML_ERROR_INVALID_TARGET;
        if (r.layout.node.Get<CKBehavior>()->IsActive())
            return BML_ERROR_BUSY;
    }
    Block writer(host.GetCKContext(), 0);
    ObjectInputs checked;
    return Write(host, writer, p, value, checked);
}
