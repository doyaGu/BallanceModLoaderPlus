// A detached CK graph owns the declared parameters. Bind, share and push use
// CK's actual storage and propagation rather than copying values on every tick.
int DeclarePorts(ModContext &host, Prepared &p) {
    auto &b = p.block;
    for (uint32_t kind = 0; kind <= BML_BEHAVIOR_LOCAL; ++kind) {
        for (const auto &port : p.graph->ports[kind]) {
            auto name = NamedBlocks::NativeText(port.name.c_str());
            if (Utf8(name.c_str()) != port.name)
                return BML_ERROR_TYPE_MISMATCH;
            auto *node = b.bb;
            const auto &v = port.initial;
            if (kind == BML_BEHAVIOR_IN || kind == BML_BEHAVIOR_OUT) {
                if (!(kind == BML_BEHAVIOR_IN ? node->CreateInput(name.data())
                                              : node->CreateOutput(name.data())))
                    return BML_ERROR_FAIL;
                continue;
            }
            if (!b.ck->GetParameterManager()->GetParameterTypeDescription(v.type))
                return BML_ERROR_TYPE_MISMATCH;
            if (kind == BML_BEHAVIOR_POUT) {
                if (!node->CreateOutputParameter(name.data(), v.type))
                    return BML_ERROR_FAIL;
                continue;
            }
            auto *value = kind == BML_BEHAVIOR_PIN
                              ? b.Literal(node->CreateInputParameter(name.data(), v.type))
                              : node->CreateLocalParameter(name.data(), v.type);
            if (int rc = Write(host, b, value, v, p.objects))
                return rc;
        }
    }
    return BML_OK;
}

int GraphError(ModContext &host, Prepared &p, const Address &a, int error) {
    if (auto *log = host.GetLogger()) {
        constexpr const char *kinds[] = {"In", "Out", "Pin", "Pout", "Local", "Target"};
        const auto key = a.key.name.value_or(std::to_string(a.key.index));
        log->Error("Graph '%s', node %zu, %s(%s) failed (%d)", p.graph->name.c_str(), a.node,
                   kinds[a.kind], key.c_str(), error);
    }
    return error;
}

int ResolveAddress(ModContext &host, Prepared &p, Address &a) {
    auto &part = p.Child(a.node);
    auto *node = part.block.bb;
    int index{};
    if (int rc = LocatePort(node, a.kind, a.key, index))
        return GraphError(host, p, a, rc);
    a.key = Selector(BML_BehaviorIndex(index));
    if (a.node && a.kind == BML_BEHAVIOR_LOCAL &&
        (!part.graph || part.graph->ports[a.kind][index].access == BML_BEHAVIOR_PRIVATE))
        return BML_ERROR_ACCESS_DENIED;
    return BML_OK;
}

CKParameterIn *SourceSlot(Prepared &p, const Address &a) {
    auto *node = p.Child(a.node).block.bb;
    return a.kind == BML_BEHAVIOR_TARGET ? node->GetTargetParameter()
                                         : node->GetInputParameter(a.key.index);
}

CKParameter *Storage(Prepared &p, const Address &a) {
    auto *node = p.Child(a.node).block.bb;
    if (a.kind == BML_BEHAVIOR_LOCAL)
        return node->GetLocalParameter(a.key.index);
    return node->GetOutputParameter(a.key.index);
}

// A derived CK object may flow into a base-object slot. Equal storage
// widths alone never make distinct semantic parameter types compatible.
bool CanFlow(CKContext *ck, CKGUID from, CKGUID to) {
    if (from == to)
        return true;
    auto *pm = ck->GetParameterManager();
    auto *a = pm->GetParameterTypeDescription(from);
    auto *b = pm->GetParameterTypeDescription(to);
    return a && b && a->Cid && b->Cid && CKIsChildClassOf(a->Cid, b->Cid);
}

bool Bound(Block &b, CKParameterIn *input);

int ApplyWire(ModContext &host, Prepared &p, const Wiring &op) {
    auto &a = op.from;
    auto &b = op.to;
    auto &dest = p.Child(b.node);
    auto *pin = InputPort(b.kind) ? SourceSlot(p, b) : nullptr;
    if (pin && Bound(dest.block, pin))
        return BML_ERROR_ACCESS_DENIED;
    if (b.node && b.kind == BML_BEHAVIOR_LOCAL &&
        dest.graph->ports[b.kind][b.key.index].access != BML_BEHAVIOR_READ_WRITE)
        return BML_ERROR_ACCESS_DENIED;
    if (op.op == Connection::Set) {
        if (b.kind == BML_BEHAVIOR_TARGET &&
            (op.literal.type != CKPGUID_OBJECT || !Resolve(host, op.literal.As<Ref>())))
            return BML_ERROR_INVALID_TARGET;
        auto *value = pin ? dest.block.Literal(pin) : Storage(p, b);
        if (int rc = Write(host, dest.block, value, op.literal, dest.objects))
            return rc;
        if (b.kind == BML_BEHAVIOR_TARGET) {
            dest.target = op.literal.As<Ref>();
            dest.block.target = Resolve(host, dest.target);
        }
    } else if (op.op == Connection::Push) {
        auto *source = static_cast<CKParameterOut *>(Storage(p, a));
        auto *storage = Storage(p, b);
        if (!CanFlow(p.block.ck, source->GetGUID(), storage->GetGUID()) ||
            source->AddDestination(storage) != CK_OK)
            return BML_ERROR_TYPE_MISMATCH;
    } else {
        dest.objects.erase(pin->GetDirectSource());
        if (op.op == Connection::Share) {
            auto *other = SourceSlot(p, a);
            if (other->GetGUID() != pin->GetGUID() || pin->ShareSourceWith(other) != CK_OK)
                return BML_ERROR_TYPE_MISMATCH;
        } else {
            auto *source = Storage(p, a);
            if (!CanFlow(p.block.ck, source->GetGUID(), pin->GetGUID()) ||
                pin->SetDirectSource(source) != CK_OK)
                return BML_ERROR_TYPE_MISMATCH;
        }
        if (b.kind == BML_BEHAVIOR_TARGET) {
            dest.target = {};
            dest.block.target = {};
        }
    }
    return BML_OK;
}

int WireData(ModContext &host, Prepared &p) {
    std::vector<Wiring> wired;
    std::vector<Address> disconnected;
    for (auto op : p.graph->instructions) {
        if (NeedsSource(op.op))
            if (int rc = ResolveAddress(host, p, op.from))
                return rc;
        if (int rc = ResolveAddress(host, p, op.to))
            return rc;
        if (op.op == Connection::Disconnect && InputPort(op.to.kind))
            disconnected.push_back(op.to);
        if (int rc = Wire(wired, std::move(op)))
            return rc;
    }
    for (const auto &a : disconnected) {
        if (std::any_of(wired.begin(), wired.end(), [&](const auto &w) { return w.to == a; }))
            continue;
        auto &dest = p.Child(a.node);
        auto *pin = SourceSlot(p, a);
        dest.objects.erase(pin->GetDirectSource());
        pin->SetDirectSource(nullptr);
        if (a.kind == BML_BEHAVIOR_TARGET) {
            dest.target = {};
            dest.block.target = {};
        }
    }
    for (const auto &op : wired)
        if (int rc = ApplyWire(host, p, op))
            return GraphError(host, p, op.to, rc);
    return BML_OK;
}

int PrepareNode(ModContext &host, const Description &d, Prepared &p, Prepared &root,
                CKBeObject *parent) {
    auto &b = p.block;
    p.owner = root.owner;
    if (!d.graph) {
        if (int rc = PrepareBlock(host, d, p, parent))
            return rc;
        if (&p != &root)
            root.leaves.push_back(&p);
        return BML_OK;
    }
    p.graph = d.graph;
    auto name = NamedBlocks::NativeText(d.graph->name.c_str());
    b.bb = static_cast<CKBehavior *>(b.ck->CreateObject(CKCID_BEHAVIOR, name.data()));
    if (!b.bb)
        return BML_ERROR_FAIL;
    b.identity = b.bb;
    b.bb->UseGraph();
    if (parent && b.bb->SetOwner(parent, FALSE) != CK_OK)
        return BML_ERROR_INVALID_OWNER;
    if (int rc = DeclarePorts(host, p))
        return rc;
    for (auto &child : d.graph->nodes) {
        auto &part = *p.children.emplace_back(std::make_unique<Prepared>(b.ck, b.owner));
        if (int rc = PrepareNode(host, child, part, root, parent))
            return rc;
        // The graph may provide the target instead of a Block literal.
        auto targetsChild = [&](const Wiring &w) {
            return w.to.node == p.children.size() && w.to.kind == BML_BEHAVIOR_TARGET;
        };
        if (!part.graph && !part.block.bb->IsUsingTarget() && part.block.bb->IsTargetable() &&
            std::any_of(d.graph->instructions.begin(), d.graph->instructions.end(), targetsChild) &&
            part.block.bb->UseTarget(TRUE) != CK_OK)
            return BML_ERROR_INVALID_TARGET;
        if (b.bb->AddSubBehavior(part.block.bb) != CK_OK)
            return BML_ERROR_INVALID_OWNER;
        part.block.bb->Activate(FALSE, FALSE);
    }
    for (auto edge : d.graph->links) {
        auto &a = edge.from;
        auto &z = edge.to;
        if (int rc = ResolveAddress(host, p, a))
            return rc;
        if (int rc = ResolveAddress(host, p, z))
            return rc;
        auto &dest = p.Child(z.node);
        auto *from =
            a.node ? p.Child(a.node).block.bb->GetOutput(a.key.index) : b.bb->GetInput(a.key.index);
        auto *to = z.node ? dest.block.bb->GetInput(z.key.index) : b.bb->GetOutput(z.key.index);
        if (!from || !to)
            return BML_ERROR_NOT_FOUND;
        root.outgoing.emplace(from, root.routes.size());
        root.routes.push_back({to, dest.graph ? nullptr : &dest, edge.delay});
    }
    return WireData(host, p);
}

// CK's graph Execute discards the error from a failed child. Schedule the
// detached graph's links here so Call and Task can propagate it. Nested graph
// boundaries share the same IO objects on their inner and outer routes.
int RunBehavior(ModContext &host, Prepared &p, int entry = -1) {
    auto *node = p.block.bb;
    if (!p.graph)
        return p.block.Execute(entry);
    std::deque<CKBehaviorIO *> signals;
    std::deque<Prepared *> readyNodes;
    auto enqueue = [&](Prepared *part) {
        if (std::find(readyNodes.begin(), readyNodes.end(), part) != readyNodes.end())
            return;
        const int priority = part->block.bb->GetPriority();
        auto pos = std::find_if(readyNodes.begin(), readyNodes.end(), [&](const auto *next) {
            return next->block.bb->GetPriority() < priority;
        });
        readyNodes.insert(pos, part);
    };
    auto deliver = [&](const Route &r) {
        r.to->Activate(TRUE);
        if (r.leaf) {
            r.leaf->block.bb->Activate(TRUE, FALSE);
            enqueue(r.leaf);
        } else {
            signals.push_back(r.to);
        }
    };
    if (entry >= 0)
        node->ActivateInput(entry, TRUE);
    for (int i = 0; i < node->GetInputCount(); ++i) {
        if (node->IsInputActive(i)) {
            node->ActivateInput(i, FALSE);
            signals.push_back(node->GetInput(i));
        }
    }
    for (auto *part : p.leaves)
        if (part->block.pending)
            enqueue(part);
    for (auto &r : p.routes)
        if (r.remaining && !--r.remaining)
            deliver(r);

    // An output fan-out is not a behavior invocation. Bound pure forwarding
    // cycles separately so they cannot exhaust the node execution budget.
    const int limit = p.block.ck->GetBehaviorManager()->GetBehaviorMaxIteration();
    int executions = 0, forwarded = 0;
    while (!signals.empty() || !readyNodes.empty()) {
        if (!signals.empty()) {
            if (forwarded++ > limit)
                return BML_ERROR_FAIL;
            auto *signal = signals.front();
            signals.pop_front();
            auto [first, last] = p.outgoing.equal_range(signal);
            for (; first != last; ++first) {
                auto &r = p.routes[first->second];
                // A Call drains all immediate boundary signals before running
                // any leaf. A reachable delay already requires another frame.
                if (entry >= 0 &&
                    (r.delay ||
                     (r.leaf && r.leaf->block.bb->GetPrototypeGuid() == VT_LOGICS_KEEPACTIVE &&
                      r.to == r.leaf->block.bb->GetInput(0))))
                    return BML_ERROR_REQUIRES_CONTINUATION;
                if (!r.delay)
                    deliver(r);
                else if (!r.remaining)
                    r.remaining = r.delay;
            }
            continue;
        }
        if (executions++ > limit)
            return BML_ERROR_FAIL;
        forwarded = 0;
        auto &part = *readyNodes.front();
        readyNodes.pop_front();
        auto &b = part.block;
        if (!b.Valid() || !p.block.Valid())
            return BML_ERROR_OBJECT_INVALID;
        if (!Null(p.owner) && !Resolve(host, p.owner))
            return BML_ERROR_INVALID_OWNER;
        if ((!Null(part.target) && !Resolve(host, part.target)) ||
            (b.bb->IsUsingTarget() && !b.bb->GetTarget()))
            return BML_ERROR_INVALID_TARGET;
        if (int rc = part.CheckObjects(host))
            return rc;
        for (int i = 0; i < b.bb->GetOutputCount(); ++i)
            b.bb->ActivateOutput(i, FALSE);
        if (int rc = b.Execute())
            return rc;
        if (!p.block.Valid())
            return BML_ERROR_OBJECT_INVALID;
        for (int i = 0; i < b.bb->GetOutputCount(); ++i)
            if (b.bb->IsOutputActive(i))
                signals.push_back(b.bb->GetOutput(i));
    }
    p.block.pending =
        std::any_of(p.routes.begin(), p.routes.end(), [](auto &r) { return r.remaining; }) ||
        std::any_of(p.leaves.begin(), p.leaves.end(), [](auto *v) { return v->block.pending; });
    return BML_OK;
}
