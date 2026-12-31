// Each draft binds to one historical graph. Installation keeps CK identities in
// draft order, even when CK sorts children by priority or names are identical.
struct Member {
    Id edit;
    std::shared_ptr<GraphData> graph;
    std::shared_ptr<const Picture> baseline;
    std::shared_ptr<const Picture> installed;
    Id key{};
    std::vector<Object> nodes;
    std::vector<Layout> added;
    std::vector<Object> addedLinks;
    LocalPermissions locals;
    std::vector<std::pair<Address, Object>> extra;
    std::vector<std::shared_ptr<Prepared>> prepared;
    std::vector<Wiring> wires;
    std::vector<Address> disconnected;
    std::vector<HookBinding> hooks;
    std::vector<HookBinding> resolvedHooks;

    const HookBinding *Custom(size_t node) const {
        for (auto &h : hooks)
            if (h.kind == HookBinding::Kind::Custom && h.address.node == node)
                return &h;
        return nullptr;
    }

    CKBehavior *Root() const { return baseline->nodes.front().node.Get<CKBehavior>(); }

    CKBehavior *Node(size_t i) const { return nodes[i].Get<CKBehavior>(); }

    CKObject *Slot(const Address &a) const {
        for (auto &[pos, object] : extra)
            if (pos == a)
                return object.Get();
        auto *n = Node(a.node);
        if (!n)
            return nullptr;
        if (a.node < graph->base->nodes.size() && (!a.node || !graph->revisions[a.node - 1])) {
            auto &ports = graph->base->nodes[a.node].ports[a.kind];
            if (!a.key.name)
                return a.key.index < ports.size() ? ports[a.key.index].object.Get() : nullptr;
        }
        int i{};
        if (LocatePort(n, a.kind, a.key, i))
            return nullptr;
        switch (a.kind) {
        case BML_BEHAVIOR_IN:
            return n->GetInput(i);
        case BML_BEHAVIOR_OUT:
            return n->GetOutput(i);
        case BML_BEHAVIOR_PIN:
            return n->GetInputParameter(i);
        case BML_BEHAVIOR_POUT:
            return n->GetOutputParameter(i);
        case BML_BEHAVIOR_TARGET:
            return n->GetTargetParameter();
        default:
            return n->GetLocalParameter(i);
        }
    }

    int Normalize(Address &a, bool writing = false) {
        if (auto *custom = Custom(a.node)) {
            if (a.kind > BML_BEHAVIOR_OUT)
                return BML_ERROR_ACCESS_DENIED;
            uint32_t count = a.kind == BML_BEHAVIOR_IN ? custom->inputs : custom->outputs;
            if (a.key.name) {
                if (*a.key.name != (a.kind == BML_BEHAVIOR_IN ? "In" : "Out") || !count)
                    return BML_ERROR_NOT_FOUND;
                if (count != 1)
                    return BML_ERROR_AMBIGUOUS;
                a.key = Selector(BML_BehaviorIndex(0));
            }
            return a.key.index < count ? BML_OK : BML_ERROR_NOT_FOUND;
        }
        auto *n = Node(a.node);
        if (!n)
            return BML_ERROR_OBJECT_INVALID;
        for (auto &newPort : graph->appended)
            if (newPort.port == a)
                return BML_OK;
        if (!a.node) {
            // New declarations belong to this draft. Existing storage retains
            // the permissions of the script or patch that introduced it.
            if (a.kind == BML_BEHAVIOR_LOCAL &&
                a.key.index < graph->base->nodes[0].ports[a.kind].size()) {
                auto *p = static_cast<CKParameter *>(Slot(a));
                if (!p)
                    return BML_ERROR_OBJECT_INVALID;
                if (StorageAccess(p) < (writing ? BML_BEHAVIOR_READ_WRITE : BML_BEHAVIOR_READ_ONLY))
                    return BML_ERROR_ACCESS_DENIED;
            }
            return BML_OK;
        }
        if (a.node < graph->base->nodes.size())
            return a.kind == BML_BEHAVIOR_LOCAL ? BML_ERROR_ACCESS_DENIED : BML_OK;
        int i{};
        if (int rc = LocatePort(n, a.kind, a.key, i))
            return rc;
        a.key = Selector(BML_BehaviorIndex(i));
        if (a.kind == BML_BEHAVIOR_LOCAL) {
            auto &d = graph->nodes[a.node - 1];
            if (!d.graph || d.graph->ports[a.kind][i].access <
                                (writing ? BML_BEHAVIOR_READ_WRITE : BML_BEHAVIOR_READ_ONLY))
                return BML_ERROR_ACCESS_DENIED;
        }
        return BML_OK;
    }

    CKGUID TypeAt(const Address &a) const {
        for (auto &port : graph->appended)
            if (port.port == a)
                return port.type;
        if (!a.node && a.kind <= BML_BEHAVIOR_LOCAL &&
            a.key.index >= graph->base->nodes[0].ports[a.kind].size())
            return graph->ports[a.kind][a.key.index].initial.type;
        auto *o = Slot(a);
        if (!o)
            return CKGUID(0, 0);
        return InputPort(a.kind) ? static_cast<CKParameterIn *>(o)->GetGUID()
                                 : static_cast<CKParameter *>(o)->GetGUID();
    }

    int Prepare(ModContext &host, ContextId ctx) {
        if (!Matches(*baseline))
            return BML_ERROR_OBJECT_INVALID;
        auto *g = Root();
        if (GraphDetail::Blocked(g))
            return BML_ERROR_BUSY;
        nodes.clear();
        added.clear();
        addedLinks.clear();
        locals.entries.clear();
        extra.clear();
        wires.clear();
        disconnected.clear();
        resolvedHooks = hooks;
        for (auto &layout : graph->base->nodes)
            nodes.push_back(layout.node);
        while (nodes.size() <= graph->nodes.size()) {
            if (Custom(nodes.size())) {
                nodes.emplace_back();
                prepared.emplace_back();
                continue;
            }
            auto &d = graph->nodes[nodes.size() - 1];
            auto part = std::make_shared<Prepared>(host.GetCKContext(), ctx);
            part->owner = Object(g->GetOwner());
            part->editing = true;
            if (int rc = PrepareNode(host, d, *part, *part, g->GetOwner()))
                return rc;
            auto *child = part->block.bb;
            child->Activate(FALSE, FALSE);
            if (!d.graph && !child->IsUsingTarget() && child->IsTargetable())
                for (auto &w : graph->instructions)
                    if (w.to.node == nodes.size() && w.to.kind == BML_BEHAVIOR_TARGET &&
                        child->UseTarget(TRUE) != CK_OK)
                        return BML_ERROR_INVALID_TARGET;
            nodes.emplace_back(child);
            prepared.push_back(std::move(part));
        }
        for (auto &hook : resolvedHooks) {
            using Kind = HookBinding::Kind;
            if (hook.kind == Kind::Tap) {
                if (int rc = Normalize(hook.address))
                    return rc;
            } else if (hook.kind == Kind::Before || hook.kind == Kind::After) {
                if (int rc = AdjacentEdge(*graph, hook.kind == Kind::Before, hook.address,
                                          [&](Address &a) { return Normalize(a); }))
                    return rc;
                hook.kind = Kind::Edge;
            }
        }
        for (auto op : graph->instructions) {
            if (int rc = Normalize(op.to, true))
                return rc;
            if (NeedsSource(op.op))
                if (int rc = Normalize(op.from))
                    return rc;
            if (op.op == Connection::Disconnect)
                disconnected.push_back(op.to);
            else if (InputPort(op.to.kind) && std::find(disconnected.begin(), disconnected.end(),
                                                        op.to) == disconnected.end()) {
                auto *pin = static_cast<CKParameterIn *>(Slot(op.to));
                auto first = graph->base->nodes.size();
                if (pin && (op.to.node < first ? (pin->GetSharedSource() || pin->GetDirectSource())
                                               : Bound(prepared[op.to.node - first]->block, pin)))
                    return BML_ERROR_ACCESS_DENIED;
            }
            if (int rc = Wire(wires, std::move(op)))
                return rc;
        }
        // Check all static types before the first game graph is touched. A
        // dynamic Refresh may still change the final layout at installation.
        for (auto &w : wires) {
            auto type = TypeAt(w.to);
            if (type == CKGUID(0, 0))
                continue;
            if (w.op == Connection::Set) {
                auto value = w.literal;
                if (value.type != CKPGUID_OBJECT)
                    if (int rc = value.Convert(type))
                        return rc;
            } else {
                auto source = TypeAt(w.from);
                if (source != CKGUID(0, 0) && (!CanFlow(host.GetCKContext(), source, type) ||
                                               (w.op == Connection::Share && source != type)))
                    return BML_ERROR_TYPE_MISMATCH;
            }
        }
        for (size_t i = 0; i < graph->links.size(); ++i) {
            auto e = graph->links[i];
            if (i < graph->base->links.size() && !e.redirected)
                continue;
            if (int rc = Normalize(e.from))
                return rc;
            if (int rc = Normalize(e.to))
                return rc;
        }
        return BML_OK;
    }

    int AssignValue(CKObject *obj, Value v) const {
        if (!obj)
            return BML_ERROR_NOT_FOUND;
        auto type = obj->GetClassID() == CKCID_PARAMETERIN
                        ? static_cast<CKParameterIn *>(obj)->GetGUID()
                        : static_cast<CKParameter *>(obj)->GetGUID();
        if (v.type != CKPGUID_OBJECT)
            if (int rc = v.Convert(type))
                return rc;
        if (int rc = NativeValue(obj->GetCKContext(), v))
            return rc;
        return GraphRuntime::Api()->Assign(
            key, obj,
            {v.type, v.bytes.data(), int(v.bytes.size()),
             bool(v.type == CKPGUID_OBJECT || v.type == CKPGUID_3DENTITY)});
    }

    int Append(Address a, const std::string &name, CKGUID type) {
        auto *n = Node(a.node);
        if (!n)
            return BML_ERROR_OBJECT_INVALID;
        auto native = NamedBlocks::NativeText(name.c_str());
        if (Utf8(native.c_str()) != name)
            return BML_ERROR_TYPE_MISMATCH;
        auto *api = GraphRuntime::Api();
        CKObject *item{};
        if (a.kind <= BML_BEHAVIOR_OUT)
            item = api->AppendIO(key, n, native.c_str(), a.kind == BML_BEHAVIOR_OUT);
        else {
            if (!n->GetCKContext()->GetParameterManager()->GetParameterTypeDescription(type))
                return BML_ERROR_TYPE_MISMATCH;
            item = api->AppendParameter(key, n, native.c_str(), type,
                                        a.kind == BML_BEHAVIOR_LOCAL ? 0
                                        : a.kind == BML_BEHAVIOR_PIN ? 1
                                                                     : 2);
        }
        if (!item)
            return BML_ERROR_FAIL;
        extra.emplace_back(a, item);
        return BML_OK;
    }

    // A nested graph attached to a game script is driven by CK, unlike a
    // detached task. Materialize its internal routes before publishing it.
    static int ConnectChildren(Id key, Prepared &p) {
        if (!p.graph)
            return BML_OK;
        for (auto &child : p.children)
            if (int rc = ConnectChildren(key, *child))
                return rc;
        for (auto e : p.graph->links) {
            if (int rc = ResolveAddress(*BML_GetModContext(), p, e.from))
                return rc;
            if (int rc = ResolveAddress(*BML_GetModContext(), p, e.to))
                return rc;
            auto *a = p.Child(e.from.node).block.bb, *b = p.Child(e.to.node).block.bb;
            auto *from =
                e.from.node ? a->GetOutput(e.from.key.index) : a->GetInput(e.from.key.index);
            auto *to = e.to.node ? b->GetInput(e.to.key.index) : b->GetOutput(e.to.key.index);
            if (!GraphRuntime::Api()->Link(key, from, to, e.delay, Flow::AllowCycle))
                return BML_ERROR_FAIL;
        }
        return BML_OK;
    }

    void Permissions(Installation &access) {
        // Record the actual literal behind each independent pin. Resolving
        // through a node must not confer write access to a shared Local.
        auto grant = [&](CKParameterIn *pin) {
            if (pin && !pin->GetSharedSource() && pin->GetDirectSource())
                access.literals.emplace_back(pin, pin->GetDirectSource());
        };
        for (auto &part : prepared) {
            added.push_back(SampleNode(Node(graph->base->nodes.size() + added.size())));
            if (!part)
                continue;
            auto &b = part->block;
            for (int i = 0; i < b.bb->GetInputParameterCount(); ++i) {
                auto *pin = b.bb->GetInputParameter(i);
                if (!Bound(b, pin))
                    grant(pin);
            }
            auto *target = b.bb->GetTargetParameter();
            if (!Bound(b, target))
                grant(target);
            locals.Capture(*part);
        }
        for (auto &w : wires)
            if (w.op == Connection::Set && InputPort(w.to.kind))
                grant(static_cast<CKParameterIn *>(Slot(w.to)));
        for (auto &[a, o] : extra)
            if (a.kind == BML_BEHAVIOR_LOCAL)
                locals.entries.emplace_back(o, graph->ports[a.kind][a.key.index].access);
    }

    // Disconnecting a destination also changes every output that pushes to it.
    template <class Visit> int VisitPushSources(CKObject *dest, Visit visit) const {
        const Object target(dest);
        for (const auto &layout : graph->base->nodes) {
            for (const auto &out : layout.ports[BML_BEHAVIOR_POUT]) {
                if (std::find(out.sources.begin(), out.sources.end(), target) == out.sources.end())
                    continue;
                if (int rc = visit(out.object.Get<CKParameterOut>()))
                    return rc;
            }
        }
        return BML_OK;
    }

    int Install(ContextId ctx, const std::shared_ptr<Installation> &generation) {
        auto *api = GraphRuntime::Api();
        auto *g = Root();
        for (size_t i = 0; i < prepared.size(); ++i) {
            auto &child = prepared[i];
            if (!child) {
                auto index = graph->base->nodes.size() + i;
                auto *n = MountHook(ctx, key, generation, *Custom(index), g, nullptr, nullptr);
                if (!n)
                    return BML_ERROR_FAIL;
                nodes[index] = Object(n);
                continue;
            }
            if (int rc = GraphDetail::Adopt(key, g, child->block.bb, child))
                return rc;
            if (int rc = ConnectChildren(key, *child))
                return rc;
        }
        for (unsigned kind : {BML_BEHAVIOR_LOCAL, BML_BEHAVIOR_IN, BML_BEHAVIOR_OUT,
                              BML_BEHAVIOR_PIN, BML_BEHAVIOR_POUT}) {
            auto &list = graph->ports[kind];
            for (size_t i = graph->base->nodes[0].ports[kind].size(); i < list.size(); ++i) {
                auto &decl = list[i];
                Address a{0, kind, Selector(BML_BehaviorIndex(uint32_t(i)))};
                if (int rc = Append(a, decl.name, decl.initial.type))
                    return rc;
                if (kind == BML_BEHAVIOR_LOCAL ||
                    (kind == BML_BEHAVIOR_PIN &&
                     std::none_of(wires.begin(), wires.end(), [&](auto &w) { return w.to == a; })))
                    if (int rc = AssignValue(Slot(a), decl.initial))
                        return rc;
            }
        }
        for (auto &op : graph->appended)
            if (int rc = Append(op.port, op.name, op.type))
                return rc;
        for (size_t i = 1; i < graph->base->nodes.size(); ++i)
            if (graph->revisions[i - 1])
                if (int rc = api->Refresh(key, Node(i)))
                    return rc;
        for (auto &a : disconnected) {
            if (!InputPort(a.kind)) {
                auto *dest = static_cast<CKParameter *>(Slot(a));
                if (!dest)
                    return BML_ERROR_NOT_FOUND;
                if (int rc = VisitPushSources(dest, [&](CKParameterOut *src) {
                        return GraphDetail::DisconnectStorage(key, src, dest);
                    }))
                    return rc;
                continue;
            }
            if (std::none_of(wires.begin(), wires.end(), [&](auto &w) { return w.to == a; }))
                if (int rc =
                        GraphDetail::DisconnectInput(key, static_cast<CKParameterIn *>(Slot(a))))
                    return rc;
        }
        for (auto &w : wires) {
            auto *b = Slot(w.to);
            if (!b)
                return BML_ERROR_NOT_FOUND;
            if (w.op == Connection::Set) {
                if (int rc = AssignValue(b, w.literal))
                    return rc;
                continue;
            }
            auto *a = Slot(w.from);
            if (!a)
                return BML_ERROR_NOT_FOUND;
            auto guid = [](CKObject *o) {
                return o->GetClassID() == CKCID_PARAMETERIN
                           ? static_cast<CKParameterIn *>(o)->GetGUID()
                           : static_cast<CKParameter *>(o)->GetGUID();
            };
            if (!CanFlow(g->GetCKContext(), guid(a), guid(b)) ||
                (w.op == Connection::Share && guid(a) != guid(b)))
                return BML_ERROR_TYPE_MISMATCH;
            int rc = w.op == Connection::Push ? api->Push(key, static_cast<CKParameterOut *>(a),
                                                          static_cast<CKParameter *>(b))
                                              : api->Bind(key, static_cast<CKParameterIn *>(b), a);
            if (rc)
                return rc;
        }
        for (size_t i = 0; i < graph->links.size(); ++i) {
            auto &edge = graph->links[i];
            bool existing = i < graph->base->links.size();
            if (existing && !edge.redirected)
                continue;
            auto *from = static_cast<CKBehaviorIO *>(Slot(edge.from));
            auto *to = static_cast<CKBehaviorIO *>(Slot(edge.to));
            if (!from || !to)
                return BML_ERROR_NOT_FOUND;
            // CheckFlow already checked the exact edge that closed each cycle.
            if (existing) {
                auto *link = graph->base->identities[i].Get<CKBehaviorLink>();
                if (int rc = api->Redirect(key, link, from, to, Flow::AllowCycle))
                    return rc;
            } else {
                auto *l = api->Link(key, from, to, edge.delay, Flow::AllowCycle);
                if (!l)
                    return BML_ERROR_FAIL;
                addedLinks.emplace_back(l);
            }
        }
        if (graph->extend)
            if (int rc = graph->extend(key))
                return rc;
        // Attach last so reverse undo returns every edge to its logical form
        // before removing an added link or its endpoints.
        for (auto &hook : resolvedHooks) {
            if (hook.kind == HookBinding::Kind::Custom)
                continue;
            auto tap = hook.kind == HookBinding::Kind::Tap;
            CKBehaviorLink *edge = nullptr;
            if (!tap) {
                const auto &existing = graph->base->identities;
                const auto i = hook.address.node;
                const auto &link =
                    i < existing.size() ? existing[i] : addedLinks.at(i - existing.size());
                edge = link.Get<CKBehaviorLink>();
            }
            auto *port = tap ? static_cast<CKBehaviorIO *>(Slot(hook.address)) : nullptr;
            if (!edge && !port)
                return BML_ERROR_OBJECT_INVALID;
            if (!MountHook(ctx, key, generation, hook, g, edge, port))
                return BML_ERROR_FAIL;
        }
        return BML_OK;
    }
};

// A replacement is staged while the old patch is still installed. Compare
// live identities, never draft indices: CK can reorder children and ports.
struct ReplacementCheck {
    const GraphData &draft;
    const Picture &base;
    std::set<CKObject *> affected;
    std::set<CKObject *> ioOwners[2];

    void Mark(CKObject *object) {
        if (object)
            affected.insert(object);
    }

    ReplacementCheck(const Member &prior, const GraphData &g) : draft(g), base(*g.base) {
        const auto &original = *prior.graph->base;
        for (size_t i = 1; i < prior.nodes.size(); ++i)
            if (i >= original.nodes.size() || prior.graph->revisions[i - 1])
                Mark(prior.Node(i));
        for (const auto &[port, object] : prior.extra) {
            Mark(object.Get());
            if (port.node)
                Mark(prior.Node(port.node));
            if (port.kind <= BML_BEHAVIOR_OUT)
                ioOwners[port.kind].insert(prior.Node(port.node));
        }
        for (const auto &wire : prior.wires) {
            Mark(prior.Slot(wire.to));
            if (wire.op == Connection::Push)
                Mark(prior.Slot(wire.from));
        }
        for (const auto &port : prior.disconnected) {
            auto *slot = prior.Slot(port);
            Mark(slot);
            if (slot && !InputPort(port.kind))
                prior.VisitPushSources(slot, [&](CKParameterOut *src) {
                    Mark(src);
                    return BML_OK;
                });
        }
        for (const auto &link : prior.addedLinks)
            Mark(link.Get());
        for (size_t i = 0; i < original.links.size(); ++i)
            if (prior.graph->links[i].redirected)
                Mark(original.identities[i].Get());
    }

    bool TouchesNode(size_t i) const {
        return i < base.nodes.size() && affected.contains(base.nodes[i].node.Get());
    }

    bool TouchesIO(size_t i, unsigned kind) const {
        return kind <= BML_BEHAVIOR_OUT && i < base.nodes.size() &&
               ioOwners[kind].contains(base.nodes[i].node.Get());
    }

    bool TouchesPort(const Address &a) const {
        if (a.node >= base.nodes.size())
            return false;
        if (TouchesNode(a.node))
            return true;
        if (a.kind > BML_BEHAVIOR_TARGET)
            return false;
        const auto &ports = base.nodes[a.node].ports[a.kind];
        if (!a.key.name)
            return a.key.index < ports.size() && affected.contains(ports[a.key.index].object.Get());
        return std::any_of(ports.begin(), ports.end(), [&](const Socket &s) {
            return s.name == *a.key.name && affected.contains(s.object.Get());
        });
    }

    bool TouchesLink(size_t i) const {
        if (i < base.identities.size() && affected.contains(base.identities[i].Get()))
            return true;
        const auto &edge = draft.links.at(i);
        return TouchesPort(edge.from) || TouchesPort(edge.to);
    }

    bool TouchesRefresh(size_t i) const {
        if (TouchesNode(i))
            return true;
        for (const auto &ports : base.nodes[i].ports)
            for (const auto &slot : ports)
                if (affected.contains(slot.object.Get()))
                    return true;
        for (size_t j = 0; j < base.links.size(); ++j) {
            const auto &edge = base.links[j];
            if ((edge.from.node == i || edge.to.node == i) &&
                affected.contains(base.identities[j].Get()))
                return true;
        }
        return false;
    }

    bool TouchesHook(const HookBinding &hook) const {
        using Kind = HookBinding::Kind;
        if (hook.kind == Kind::Custom)
            return false;
        if (hook.kind == Kind::Tap)
            return TouchesPort(hook.address);
        if (hook.kind == Kind::Edge)
            return TouchesLink(hook.address.node);
        // A named IO may still be awaiting layout resolution during Prepare.
        if (TouchesNode(hook.address.node))
            return true;
        for (size_t i = 0; i < draft.links.size(); ++i) {
            const auto &edge = draft.links[i];
            const auto &port = hook.kind == Kind::Before ? edge.to : edge.from;
            if (port.node == hook.address.node && TouchesLink(i))
                return true;
        }
        return false;
    }

    bool Overlaps() const {
        for (unsigned k : {BML_BEHAVIOR_IN, BML_BEHAVIOR_OUT})
            if (TouchesIO(0, k) && draft.ports[k].size() > base.nodes[0].ports[k].size())
                return true;
        for (size_t i = 1; i < base.nodes.size(); ++i)
            if (draft.revisions[i - 1] && TouchesRefresh(i))
                return true;
        for (const auto &hook : draft.hooks)
            if (TouchesHook(hook))
                return true;
        for (const auto &entry : draft.appended)
            if (TouchesNode(entry.port.node) || TouchesIO(entry.port.node, entry.port.kind))
                return true;
        for (const auto &w : draft.instructions)
            if (TouchesPort(w.to) || (NeedsSource(w.op) && TouchesPort(w.from)))
                return true;
        for (size_t i = 0; i < draft.links.size(); ++i)
            if ((i >= base.links.size() || draft.links[i].redirected) && TouchesLink(i))
                return true;
        return false;
    }
};

struct Batch {
    ContextId ctx;
    std::string name;
    std::vector<Member> parts;
    std::shared_ptr<Installation> generation;
    bool closed = false;

    bool ConflictsWith(const Member &candidate) const {
        auto *root = candidate.Root();
        for (const auto &prior : parts) {
            // A different root can still be a descendant that undo would delete.
            if (GraphDetail::OwnsSubgraph(prior.key, root))
                return true;
            if (ReplacementCheck(prior, *candidate.graph).Overlaps())
                return true;
        }
        return false;
    }

    int Undo() {
        generation.reset();
        int rc = BML_OK;
        for (auto i = parts.rbegin(); i != parts.rend(); ++i) {
            i->prepared.clear();
            i->installed.reset();
            if (i->key) {
                if (GraphRuntime::Api()->Close(ctx, i->key))
                    rc = BML_ERROR_ROLLBACK_CONFLICT;
                else
                    i->key = 0;
            }
        }
        if (rc)
            closed = true;
        return rc;
    }

    int Start(ModContext &host) {
        auto *api = GraphRuntime::Api();
        int rc = Runtime::Guard([&]() -> int {
            auto next = std::make_shared<Installation>();
            for (auto &p : parts)
                if (int err = p.Prepare(host, ctx))
                    return err;
            for (auto &p : parts) {
                if (!Matches(*p.baseline))
                    return BML_ERROR_OBJECT_INVALID;
                if (int err = api->Open(ctx, p.Root(), &p.key))
                    return err;
                int error = Runtime::Guard([&] { return p.Install(ctx, next); });
                if (int err = api->Finish(ctx, p.key, error)) {
                    if (GraphDetail::Blocked(p.Root())) {
                        if (auto *log = host.GetLogger())
                            log->Error("Patch %s failed (%d), rollback incomplete", name.c_str(),
                                       err);
                        return BML_ERROR_ROLLBACK_CONFLICT;
                    }
                    p.key = 0;
                    return err;
                }
                p.Permissions(*next);
                p.prepared.clear();
            }
            for (auto &p : parts) {
                p.installed = Sample(p.Root(), p.baseline->view);
                if (!p.installed)
                    return BML_ERROR_OBJECT_INVALID;
            }
            generation = std::move(next);
            return BML_OK;
        });
        if (rc && Undo()) {
            // World logs each retained undo entry. Keep the original error
            // when a different member fails to roll back.
            if (rc != BML_ERROR_ROLLBACK_CONFLICT)
                if (auto *log = host.GetLogger())
                    log->Error("Patch %s failed (%d), rollback incomplete", name.c_str(), rc);
            return BML_ERROR_ROLLBACK_CONFLICT;
        }
        return rc;
    }

    bool Lost() const {
        for (auto &p : parts)
            if (!p.Root() || (generation && !GraphRuntime::Api()->Valid(ctx, p.key)))
                return true;
        return false;
    }
};

std::map<Id, PatchData> patches;
bool checkPatches = false;

bool OpenPatch(Id id) {
    auto it = patches.find(id);
    return it != patches.end() && !it->second->closed && !it->second->Lost();
}

int CloseBatch(Id id) {
    auto it = patches.find(id);
    if (it == patches.end())
        return BML_OK;
    auto patch = it->second;
    patch->closed = true;
    patch->generation.reset();
    const bool defer = EditingLocked() ||
                       std::any_of(patch->parts.begin(), patch->parts.end(), [](const Member &part) {
                           return part.Root() && GraphDetail::InFlight(part.Root());
                       });
    if (defer) {
        for (auto &part : patch->parts)
            if (part.key)
                GraphDetail::RequestClose(patch->ctx, part.key);
        checkPatches = true;
        return BML_OK;
    }
    Mutation guard;
    int rc = patch->Undo();
    for (auto &part : patch->parts) {
        part.hooks.clear();
        part.resolvedHooks.clear();
    }
    if (!rc)
        patches.erase(id);
    else
        checkPatches = true;
    return rc;
}

void ReleasePatch(Id id) {
    CloseBatch(id);
}

void DrainPatches() {
    if (!BML_GetModContext() || !BML_GetModContext()->IsMainThread() || executionDepth ||
        !std::exchange(checkPatches, false))
        return;
    for (auto it = patches.begin(); it != patches.end();) {
        auto &[id, b] = *it++;
        if (b->closed || b->Lost())
            CloseBatch(id);
    }
}

void RetirePatches(ContextId ctx) {
    for (auto it = patches.begin(); it != patches.end();) {
        auto [id, b] = *it++;
        if (!ctx || ctx == b->ctx) {
            CloseBatch(id);
            // An unresolved World change retains its own undo log after retirement.
            patches.erase(id);
        }
    }
}

int BML_CDECL ClosePatch(ContextId ctx, Id id) {
    return Access(
        ctx,
        [&] {
            PatchData b;
            return Lookup(ctx, id, b) ? CloseBatch(id) : BML_ERROR_INVALID_HANDLE;
        },
        Runtime::Access::Release);
}

int BML_CDECL SetEnabled(ContextId ctx, Id id, uint32_t enabled) {
    if (enabled > 1)
        return BML_ERROR_INVALID_PARAMETER;
    return NamedBlocks::Run(ctx, [&](ModContext &host, bool) {
        DrainIfReady();
        if (EditingLocked())
            return BML_ERROR_BUSY;
        PatchData b;
        if (!Lookup(ctx, id, b) || !OpenPatch(id))
            return BML_ERROR_INVALID_HANDLE;
        for (auto &p : b->parts)
            if (GraphDetail::Blocked(p.Root()))
                return BML_ERROR_BUSY;
        if (bool(b->generation) == bool(enabled))
            return BML_OK;
        Mutation guard;
        if (enabled)
            return b->Start(host);
        std::vector<bool> intact;
        intact.reserve(b->parts.size());
        for (const auto &p : b->parts)
            intact.push_back(p.installed && Matches(*p.installed));
        if (int rc = b->Undo())
            return rc;
        for (size_t i = 0; i < b->parts.size(); ++i) {
            auto &p = b->parts[i];
            auto base = Sample(p.Root(), p.baseline->view);
            if (!base) {
                b->closed = true;
                return BML_ERROR_OBJECT_INVALID;
            }
            if (intact[i])
                p.baseline = std::move(base);
            else if (auto rebased = Rebase(*p.baseline, *base))
                p.baseline = std::move(rebased);
        }
        return BML_OK;
    });
}

int Submit(ContextId ctx, Id replace, const Id *edits, size_t count, const char *name, Id *out) {
    if (!edits || !count || (name && !utils::IsValidUtf8(name)))
        return BML_ERROR_INVALID_PARAMETER;
    return NamedBlocks::Run(ctx, [&](ModContext &host, bool) {
        DrainIfReady();
        if (EditingLocked())
            return BML_ERROR_BUSY;
        Mutation guard;
        PatchData old;
        if (replace && (!Lookup(ctx, replace, old) || !OpenPatch(replace) || !old->generation))
            return BML_ERROR_INVALID_HANDLE;
        if (old)
            for (auto &prior : old->parts)
                if (GraphDetail::Blocked(prior.Root()))
                    return BML_ERROR_BUSY;
        auto b = std::make_shared<Batch>();
        b->ctx = ctx;
        b->name = old ? old->name : name ? name : "";
        std::set<CKBehavior *> roots;
        for (size_t i = 0; i < count; ++i) {
            Description d;
            if (!Lookup(ctx, edits[i], d) || !d.graph || !d.graph->base)
                return BML_ERROR_INVALID_HANDLE;
            if (d.graph->sealed)
                return BML_ERROR_FROZEN;
            auto &p = b->parts.emplace_back(Member{edits[i], d.graph, d.graph->base});
            p.hooks = d.graph->hooks;
            if (!p.Root() || !Matches(*p.baseline))
                return BML_ERROR_OBJECT_INVALID;
            if (GraphDetail::Blocked(p.Root()))
                return BML_ERROR_BUSY;
            if (!roots.insert(p.Root()).second)
                return BML_ERROR_INVALID_PARAMETER;
            if (old && old->ConflictsWith(p))
                return BML_ERROR_BUSY;
        }
        Id id = replace;
        if (!old) {
            if (int rc = Store(ctx, b, &id))
                return rc;
            if (int rc = Runtime::Guard([&] {
                    patches.emplace(id, b);
                    return BML_OK;
                })) {
                Drop(ctx, id);
                return rc;
            }
        }
        int rc = b->Start(host);
        if (rc) {
            if (!old) {
                patches.erase(id);
                Drop(ctx, id);
            }
            return rc;
        }
        if (old) {
            if (old->Undo()) {
                b->Undo();
                return BML_ERROR_ROLLBACK_CONFLICT;
            }
            for (auto &p : b->parts) {
                p.installed = Sample(p.Root(), p.baseline->view);
                if (!p.installed) {
                    b->Undo();
                    return BML_ERROR_OBJECT_INVALID;
                }
            }
            *old = std::move(*b);
            b = old;
        }
        for (auto &p : b->parts) {
            p.graph->sealed = true;
            p.graph->hooks.clear();
        }
        if (out)
            *out = id;
        return BML_OK;
    });
}

int BML_CDECL Commit(ContextId ctx, const Id *edits, size_t count, const char *name, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return Submit(ctx, 0, edits, count, name, out);
}

int BML_CDECL Replace(ContextId ctx, Id id, const Id *edits, size_t count) {
    return id ? Submit(ctx, id, edits, count, nullptr, nullptr) : BML_ERROR_INVALID_HANDLE;
}

int BML_CDECL ResolveSymbol(ContextId ctx, Id id, Id symbol, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return Access(ctx, [&] {
        PatchData b;
        Symbol s;
        if (!Lookup(ctx, id, b) || !OpenPatch(id) || !b->generation || !Lookup(ctx, symbol, s) ||
            s.role == Role::Link)
            return BML_ERROR_INVALID_HANDLE;
        for (auto &p : b->parts) {
            if (p.edit != s.graph)
                continue;
            auto a = s.address;
            if (a.node && p.graph->revisions[a.node - 1] != s.revision)
                return BML_ERROR_INVALID_HANDLE;
            auto *n = p.Node(a.node);
            if (!n)
                return BML_ERROR_OBJECT_INVALID;
            Live r{SampleNode(n)};
            auto first = p.graph->base->nodes.size();
            if (a.node >= first && p.added.at(a.node - first) != r.layout)
                return BML_ERROR_OBJECT_INVALID;
            r.managed = true;
            r.installation = b->generation;

            if (s.role == Role::Port) {
                auto *o = p.Slot(a);
                if (!o)
                    return BML_ERROR_NOT_FOUND;
                r.kind = a.kind;
                auto &list = r.layout.ports[a.kind];
                auto at = std::find_if(list.begin(), list.end(),
                                       [&](auto &v) { return v.object.Get() == o; });
                if (at == list.end())
                    return BML_ERROR_OBJECT_INVALID;
                r.index = int(at - list.begin());
            }
            return Store(ctx, std::move(r), out);
        }
        return BML_ERROR_INVALID_HANDLE;
    });
}
