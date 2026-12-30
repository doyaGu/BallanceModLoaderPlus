// Instance and port handles point at an execution generation. A weak reference
// can be copied freely; only LockInstance acquires another strong reference.
int BML_CDECL InstanceRef(ContextId ctx, Id instance, Id *weak) {
    if (!weak)
        return BML_ERROR_INVALID_PARAMETER;
    *weak = 0;
    return NamedBlocks::Run(
        ctx,
        [&](ModContext &host, bool) -> int {
            Run run;
            if (int rc = FindInstance(host, ctx, instance, run))
                return rc;
            if (instance != run->id)
                return BML_ERROR_INVALID_HANDLE;
            return Store(ctx, Endpoint{run->id}, weak);
        },
        Runtime::Access::Inspect);
}

int BML_CDECL LockInstance(ContextId ctx, Id weak, Id *strong) {
    if (!strong)
        return BML_ERROR_INVALID_PARAMETER;
    *strong = 0;
    return NamedBlocks::Run(
        ctx,
        [&](ModContext &host, bool) -> int {
            Run run;
            if (int rc = FindInstance(host, ctx, weak, run))
                return rc;
            if (weak == run->id)
                return BML_ERROR_INVALID_HANDLE;
            if (int rc = Retain(ctx, run->id))
                return rc;
            *strong = run->id;
            return BML_OK;
        },
        Runtime::Access::Inspect);
}

int BML_CDECL CloseInstance(ContextId ctx, Id id) {
    return Access(
        ctx,
        [&]() -> int {
            Id source{};
            if (int rc = Visit<Endpoint>(ctx, id, [&](const Endpoint &ref) {
                    source = ref.instance ? ref.instance : id;
                    return ref.IsPort() ? BML_ERROR_INVALID_HANDLE : BML_OK;
                }))
                return rc;
            Stop(FindRun(ctx, source));
            return BML_OK;
        },
        Runtime::Access::Release);
}

int BML_CDECL Activate(ContextId ctx, Id id, Key input, uint32_t mode) {
    if (mode > BML_BEHAVIOR_WITH_PARENT)
        return BML_ERROR_INVALID_PARAMETER;
    Live live;
    if (Lookup(ctx, id, live))
        return Play(ctx, id, input, mode, false);
    if (mode != BML_BEHAVIOR_DEFAULT)
        return BML_ERROR_INVALID_PARAMETER;
    return NamedBlocks::Run(ctx, [&](ModContext &host, bool) -> int {
        Run run;
        if (int rc = FindInstance(host, ctx, id, run))
            return rc;
        if (!Null(run->target) && !Resolve(host, run->target))
            return BML_ERROR_INVALID_TARGET;
        if (int rc = run->CheckObjects(host))
            return rc;
        auto *node = run->block.bb;
        int index{};
        if (int rc = Locate(
                Selector(input), node->GetInputCount(), [&](int i) { return node->GetInput(i); },
                index))
            return rc;
        // Do not modify CK's input set during an active invocation.
        ready.insert(run->id);
        run->inputs.insert(index);
        return BML_OK;
    });
}

int BML_CDECL Port(ContextId ctx, Id parent, uint32_t kind, Key key, Id *out) {
    if (!ctx)
        return DraftPort(parent, kind, key, out);
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return NamedBlocks::Run(
        ctx,
        [&](ModContext &host, bool) -> int {
            {
                std::unique_lock lock(mutex);
                auto it = items.find(parent);
                if (it != items.end() && it->second.owner == ctx &&
                    !std::holds_alternative<Endpoint>(it->second.data) &&
                    !std::holds_alternative<Snapshot>(it->second.data)) {
                    lock.unlock();
                    return ScenePort(ctx, parent, kind, key, out);
                }
            }
            if (kind == BML_BEHAVIOR_OUT) {
                uint32_t active{};
                int rc = OutputActive(ctx, parent, key, &active);
                if (rc != BML_ERROR_INVALID_HANDLE)
                    return rc ? rc : Store(ctx, Signal{active != 0}, out);
            }
            Run run;
            if (int rc = FindInstance(host, ctx, parent, run))
                return rc;
            int index{};
            if (int rc = LocatePort(run->block.bb, kind, Selector(key), index))
                return rc;
            if (kind == BML_BEHAVIOR_LOCAL &&
                (!run->graph || run->graph->ports[kind][index].access == BML_BEHAVIOR_PRIVATE))
                return BML_ERROR_ACCESS_DENIED;
            return Store(ctx, Endpoint{run->id, kind, index}, out);
        },
        Runtime::Access::Inspect);
}

int BML_CDECL IsActive(ContextId ctx, Id id, uint32_t *active) {
    if (!active)
        return BML_ERROR_INVALID_PARAMETER;
    *active = 0;
    return NamedBlocks::Run(
        ctx,
        [&](ModContext &host, bool) -> int {
            Live live;
            if (Lookup(ctx, id, live)) {
                if (!Current(live))
                    return BML_ERROR_INVALID_HANDLE;
                if (live.kind == UINT32_MAX)
                    *active = live.layout.node.Get<CKBehavior>()->IsActive() != FALSE;
                else if (live.kind <= BML_BEHAVIOR_OUT)
                    *active = live.layout.ports[live.kind][live.index]
                                  .object.Get<CKBehaviorIO>()
                                  ->IsActive() != FALSE;
                else
                    return BML_ERROR_INVALID_HANDLE;
                return BML_OK;
            }
            if (Visit<Signal>(ctx, id, [&](Signal s) {
                    *active = s.active;
                    return BML_OK;
                }) == BML_OK)
                return BML_OK;
            Run run;
            Endpoint port;
            if (int rc = FindInstance(host, ctx, id, run, &port))
                return rc;
            auto *node = run->block.bb;
            if (port.kind == BML_BEHAVIOR_IN)
                *active = run->inputs.contains(port.index) || node->IsInputActive(port.index);
            else if (port.kind == BML_BEHAVIOR_OUT)
                *active = node->IsOutputActive(port.index) != FALSE;
            else
                return BML_ERROR_INVALID_HANDLE;
            return BML_OK;
        },
        Runtime::Access::Inspect);
}

int ReadPort(ModContext &host, Execution &run, Endpoint port, Value &value) {
    auto *node = run.block.bb;
    CKParameter *source{};
    CKParameterIn *input{};
    switch (port.kind) {
    case BML_BEHAVIOR_LOCAL:
        source = node->GetLocalParameter(port.index);
        break;
    case BML_BEHAVIOR_TARGET:
        if (!Resolve(host, run.target))
            return BML_ERROR_INVALID_TARGET;
        input = node->GetTargetParameter();
        source = input->GetRealSource();
        break;
    case BML_BEHAVIOR_PIN:
        input = node->GetInputParameter(port.index);
        source = input->GetRealSource();
        break;
    case BML_BEHAVIOR_POUT:
        if (run.managed == Prepared::Managed::Load) {
            if (!run.loaded || port.index < 0 || port.index > 1)
                return BML_ERROR_NOT_READY;
            value = run.loaded[port.index];
            return BML_OK;
        }
        source = node->GetOutputParameter(port.index);
        break;
    default:
        return BML_ERROR_INVALID_HANDLE;
    }
    auto it = run.objects.find(source);
    if (it != run.objects.end() && !Null(it->second) && !host.ObjectRefs().Resolve(it->second))
        return BML_ERROR_OBJECT_INVALID;
    return ReadParameter(host, source, value, input);
}

int BML_CDECL ReadValue(ContextId ctx, Id id, Guid type, void *out, size_t *bytes) {
    if (!bytes)
        return BML_ERROR_INVALID_PARAMETER;
    return NamedBlocks::Run(
        ctx,
        [&](ModContext &host, bool) -> int {
            int rc =
                Visit<Value>(ctx, id, [&](const Value &v) { return v.Read(type, out, bytes); });
            if (rc != BML_ERROR_INVALID_HANDLE)
                return rc;
            rc = Visit<Snapshot>(ctx, id, [&](const Snapshot &s) {
                return s.extracted ? s.extracted->Read(type, out, bytes) : BML_ERROR_TYPE_MISMATCH;
            });
            if (rc != BML_ERROR_INVALID_HANDLE)
                return rc;
            Run run;
            Endpoint port;
            Live live;
            if (Lookup(ctx, id, live)) {
                Value v;
                if (int e = LiveValue(host, ctx, live, v, false))
                    return e;
                return v.Read(type, out, bytes);
            }
            if (int e = FindInstance(host, ctx, id, run, &port))
                return e;
            Value value;
            if (int e = ReadPort(host, *run, port, value))
                return e;
            return value.Read(type, out, bytes);
        },
        Runtime::Access::Inspect);
}

bool Bound(Block &b, CKParameterIn *input) {
    if (!input || input->GetSharedSource())
        return true;
    auto *source = input->GetDirectSource();
    return source && std::none_of(b.literals.begin(), b.literals.end(), [&](const auto &stamp) {
               return stamp.object == source && stamp.Valid(b.ck);
           });
}

int ChangeTarget(ModContext &host, Execution &run, const Value &v) {
    if (run.Busy())
        return BML_ERROR_BUSY;
    if (v.type != CKPGUID_OBJECT)
        return BML_ERROR_TYPE_MISMATCH;
    auto &b = run.block;
    auto *input = b.bb->GetTargetParameter();
    if (Bound(b, input))
        return BML_ERROR_ACCESS_DENIED;
    if (HasOpaqueState(b))
        return BML_ERROR_FROZEN;
    auto ref = v.As<Ref>();
    auto *target = Resolve(host, ref);
    if (!target || !CKIsChildClassOf(target, b.bb->GetCompatibleClassID()))
        return BML_ERROR_INVALID_TARGET;
    if (!b.Set(b.Literal(input), target->GetID()))
        return BML_ERROR_FAIL;
    b.target = NamedBlocks::Stamp(target);
    run.target = ref;
    return BML_OK;
}

int BML_CDECL WriteValue(ContextId ctx, Id id, const BML_BehaviorValue *raw) {
    if (!raw)
        return BML_ERROR_INVALID_PARAMETER;
    return NamedBlocks::Run(ctx, [&](ModContext &host, bool) -> int {
        Live live;
        if (Lookup(ctx, id, live)) {
            Value v;
            if (int e = v.Assign(*raw, host.GetCKContext()))
                return e;
            return LiveValue(host, ctx, live, v, true);
        }
        Run run;
        Endpoint port;
        if (int rc = FindInstance(host, ctx, id, run, &port))
            return rc;
        bool local = port.kind == BML_BEHAVIOR_LOCAL && run->graph &&
                     run->graph->ports[port.kind][port.index].access == BML_BEHAVIOR_READ_WRITE;
        if (!local && !InputPort(port.kind))
            return BML_ERROR_ACCESS_DENIED;
        Value value;
        if (int rc = value.Assign(*raw, host.GetCKContext()))
            return rc;
        if (port.kind == BML_BEHAVIOR_TARGET)
            return ChangeTarget(host, *run, value);
        auto &block = run->block;
        if (local)
            return Write(host, block, block.bb->GetLocalParameter(port.index), std::move(value),
                         run->objects);
        auto *input = block.bb->GetInputParameter(port.index);
        if (Bound(block, input))
            return BML_ERROR_ACCESS_DENIED;
        return Write(host, block, block.Pin(port.index), std::move(value), run->objects);
    });
}
