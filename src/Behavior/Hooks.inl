// The draft owns each accepted callable until a successful commit. Installed
// CK listeners only borrow it, so retained undo records never keep Mod code.
enum class HookSite { Edge, Before, After, Tap };

bool ValidHook(const BML_BehaviorHook *hook) {
    return hook && hook->StructSize >= sizeof(*hook) && hook->Invoke;
}

// A newly added BB can use named IO whose positions are not known until
// Settings have run. Resolve it in Prepare using the same rule as an old IO.
template <class ResolvePort>
int AdjacentEdge(const GraphData &g, bool before, Address &where, ResolvePort resolve) {
    size_t found = SIZE_MAX;
    for (size_t i = 0; i < g.links.size(); ++i) {
        const auto &edge = g.links[i];
        auto port = before ? edge.to : edge.from;
        if (port.node != where.node)
            continue;
        if (port.key.name)
            if (auto rc = resolve(port))
                return rc;
        if (port.key.index != 0)
            continue;
        if (found != SIZE_MAX)
            return BML_ERROR_AMBIGUOUS;
        found = i;
    }
    if (found == SIZE_MAX)
        return BML_ERROR_NOT_FOUND;
    where = {found};
    return BML_OK;
}

template <HookSite site>
int BML_CDECL RegisterHook(ContextId ctx, Id edit, Id anchor, const BML_BehaviorHook *hook) {
    if (!ctx || !ValidHook(hook))
        return BML_ERROR_INVALID_PARAMETER;
    return Author(ctx, edit, [&](GraphData &g) {
        constexpr bool tap = site == HookSite::Tap;
        constexpr auto role = tap ? Role::Port : site == HookSite::Edge ? Role::Link : Role::Node;
        auto *a = GetAddress(edit, anchor, role);
        if (!g.base || !a)
            return BML_ERROR_INVALID_HANDLE;
        if (tap && (!a->node || a->kind != BML_BEHAVIOR_OUT))
            return BML_ERROR_INVALID_PARAMETER;
        Address where = *a;
        using Kind = HookBinding::Kind;
        Kind kind = tap ? Kind::Tap : Kind::Edge;
        if constexpr (role == Role::Node) {
            constexpr bool before = site == HookSite::Before;
            int rc = AdjacentEdge(g, before, where, [](Address &) { return BML_ERROR_NOT_READY; });
            if (rc == BML_ERROR_NOT_READY)
                kind = before ? Kind::Before : Kind::After;
            else if (rc)
                return rc;
        }
        auto action = std::make_shared<HookAction>();
        g.hooks.push_back({kind, where, tap ? "Tap" : "Hook", 1, tap ? 0u : 1u, action});
        action->callback = *hook;
        return BML_OK;
    });
}

int BML_CDECL CreateHook(ContextId ctx, Id edit, const char *name, uint32_t inputs,
                         uint32_t outputs, const BML_BehaviorHook *hook, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    if (!ctx || !ValidHook(hook) || !name || !*name || !utils::IsValidUtf8(name) || !inputs ||
        inputs > 65535 || outputs > 65535)
        return BML_ERROR_INVALID_PARAMETER;
    return Author(ctx, edit, [&](GraphData &g) {
        if (!g.base)
            return BML_ERROR_INVALID_HANDLE;
        auto action = std::make_shared<HookAction>();
        Address a{g.nodes.size() + 1};
        g.nodes.reserve(a.node);
        g.revisions.reserve(a.node);
        g.hooks.push_back({HookBinding::Kind::Custom, a, name, inputs, outputs, action});
        g.nodes.emplace_back();
        g.revisions.push_back(0);
        int rc = Runtime::Guard([&] { return Publish(edit, Role::Node, a, out); });
        if (rc) {
            g.nodes.pop_back();
            g.revisions.pop_back();
            g.hooks.pop_back();
            return rc;
        }
        action->callback = *hook;
        return BML_OK;
    });
}

struct HookBridge {
    ContextId ctx;
    std::weak_ptr<HookAction> action;
    std::weak_ptr<Installation> generation;

    static int BML_CDECL Invoke(void *user, GraphDetail::Execution *call) {
        auto &bridge = *static_cast<HookBridge *>(user);
        auto action = bridge.action.lock();
        if (!action || action->failed || bridge.generation.expired())
            return BML_OK;
        int rc = Runtime::Guard([&] {
            Borrow frame{bridge.ctx, 0};
            if (int err = Store(bridge.ctx, HookFrame{call, bridge.generation}, &frame.id))
                return err;
            return action->callback.Invoke(action->callback.UserData, bridge.ctx, frame.id);
        });
        if (rc)
            action->failed = true;
        return rc;
    }

    static void BML_CDECL Release(void *user) {
        std::unique_ptr<HookBridge> bridge(static_cast<HookBridge *>(user));
        if (auto a = bridge->action.lock(); a && a->failed) {
            auto cb = std::exchange(a->callback, {});
            ReleaseCallback(cb.Release, cb.UserData);
        }
    }
};

CKBehavior *MountHook(ContextId ctx, Id key, const std::shared_ptr<Installation> &generation,
                      const HookBinding &hook, CKBehavior *root, CKBehaviorLink *link,
                      CKBehaviorIO *port) {
    auto bridge = std::make_unique<HookBridge>(HookBridge{ctx, hook.action, generation});
    auto name = NamedBlocks::NativeText(hook.name.c_str());
    if (Utf8(name.c_str()) != hook.name)
        return nullptr;
    auto *node =
        GraphRuntime::Api()->Hook(key, root, link, port, name.c_str(), hook.inputs, hook.outputs,
                                  {bridge.get(), HookBridge::Invoke, HookBridge::Release});
    if (node)
        bridge.release();
    return node;
}

template <class F> int WithFrame(ContextId ctx, Id id, F fn) {
    return Access(ctx, [&] {
        HookFrame f;
        if (!Lookup(ctx, id, f))
            return BML_ERROR_INVALID_HANDLE;
        return fn(f, *f.call);
    });
}

int BML_CDECL HookNode(ContextId ctx, Id frame, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return WithFrame(ctx, frame, [&](HookFrame &f, auto &e) {
        if (f.installation.expired())
            return BML_ERROR_INVALID_HANDLE;
        Live r{SampleNode(e.node)};
        r.managed = true;
        r.installation = f.installation;
        return Store(ctx, std::move(r), out);
    });
}

int BML_CDECL HookDeltaTime(ContextId ctx, Id frame, float *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return WithFrame(ctx, frame, [&](auto &, auto &e) {
        *out = e.delta;
        return BML_OK;
    });
}

int BML_CDECL HookInputActive(ContextId ctx, Id frame, uint32_t i, uint32_t *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return WithFrame(ctx, frame, [&](auto &, auto &e) {
        if (i >= uint32_t(e.node->GetInputCount()))
            return BML_ERROR_NOT_FOUND;
        *out = e.inputs[i];
        return BML_OK;
    });
}

int BML_CDECL HookIsSkipped(ContextId ctx, Id frame, uint32_t *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    return WithFrame(ctx, frame, [&](auto &, auto &e) {
        *out = e.skip && *e.skip;
        return BML_OK;
    });
}

int BML_CDECL Skip(ContextId ctx, Id frame) {
    return WithFrame(ctx, frame, [](auto &, auto &e) {
        if (!e.skip)
            return BML_ERROR_ACCESS_DENIED;
        *e.skip = true;
        return BML_OK;
    });
}

int BML_CDECL ActivateOutput(ContextId ctx, Id frame, uint32_t i) {
    return WithFrame(ctx, frame, [&](auto &, auto &e) {
        if (!e.outputs)
            return BML_ERROR_ACCESS_DENIED;
        if (i >= uint32_t(e.node->GetOutputCount()))
            return BML_ERROR_NOT_FOUND;
        e.outputs[i] = 1;
        return BML_OK;
    });
}

int BML_CDECL ActivateAllOutputs(ContextId ctx, Id frame) {
    return WithFrame(ctx, frame, [](auto &, auto &e) {
        if (!e.outputs)
            return BML_ERROR_ACCESS_DENIED;
        std::fill_n(e.outputs, e.node->GetOutputCount(), 1);
        return BML_OK;
    });
}
