// The scene owns scheduling. The service owns the native graph and literals,
// and removes the script from its owner before releasing those resources.
struct SceneScript : Prepared {
    Id links{};
    LocalPermissions locals;
    bool closing = false, started = false;
    using Prepared::Prepared;

    CKBehavior *Root() const {
        if (closing || !block.Valid())
            return nullptr;
        auto *parent = Resolve(*BML_GetModContext(), owner);
        if (!parent || block.bb->GetOwner() != parent)
            return nullptr;
        for (int i = 0; i < parent->GetScriptCount(); ++i)
            if (parent->GetScript(i) == block.bb)
                return block.bb;
        return nullptr;
    }
};

std::map<Id, std::shared_ptr<SceneScript>> scripts;
bool checkScripts = false;

uint32_t StorageAccess(CKParameter *storage, uint32_t fallback) {
    if (storage->GetClassID() != CKCID_PARAMETERLOCAL)
        return BML_BEHAVIOR_READ_ONLY;
    if (auto *owner = CKBehavior::Cast(storage->GetOwner())) {
        int pos = owner->GetLocalParameterPosition(static_cast<CKParameterLocal *>(storage));
        if (pos >= 0) {
            if (owner->IsLocalParameterSetting(pos))
                return BML_BEHAVIOR_READ_ONLY;
            // A binding does not publish the native block's internal state.
            if (owner->IsUsingFunction())
                return BML_BEHAVIOR_PRIVATE;
        }
    }
    if (GraphDetail::RetiringLocal(storage))
        return BML_BEHAVIOR_PRIVATE;
    for (const auto &[_, patch] : patches)
        for (auto &part : patch->parts)
            if (auto access = part.locals.Find(storage))
                return patch->closed ? BML_BEHAVIOR_PRIVATE : *access;
    for (const auto &[_, script] : scripts)
        if (auto access = script->locals.Find(storage))
            return script->closing ? BML_BEHAVIOR_PRIVATE : *access;
    return fallback;
}

CKBehavior *ScriptRoot(ContextId ctx, Id id) {
    auto pos = scripts.find(id);
    if (pos == scripts.end() || pos->second->block.owner != ctx)
        return nullptr;
    return pos->second->Root();
}

int ReleaseScript(Id id) {
    auto it = scripts.find(id);
    if (it == scripts.end())
        return BML_OK;
    auto s = it->second;
    s->closing = true;
    if (executionDepth || GraphRuntime::Editing() ||
        (s->block.Valid() && GraphDetail::InFlight(s->block.bb))) {
        if (s->links)
            GraphDetail::RequestClose(s->block.owner, s->links);
        checkScripts = true;
        return BML_OK;
    }
    Mutation guard;
    scripts.erase(it);
    if (s->block.Valid()) {
        auto *n = s->block.bb;
        n->Activate(FALSE, FALSE);
        if (auto *owner = n->GetOwner())
            owner->RemoveScript(n->GetID());
    }
    if (s->links)
        GraphRuntime::Api()->Close(s->block.owner, s->links);
    s.reset();
    return BML_OK;
}

void RetireScripts(ContextId ctx) {
    for (auto it = scripts.begin(); it != scripts.end();) {
        auto &[id, s] = *it++;
        if (!ctx || ctx == s->block.owner)
            ReleaseScript(id);
    }
}

void DrainScripts() {
    if (!BML_GetModContext() || !BML_GetModContext()->IsMainThread() || executionDepth ||
        !std::exchange(checkScripts, false))
        return;
    for (auto it = scripts.begin(); it != scripts.end();) {
        auto &[id, s] = *it++;
        if (!s->Root())
            ReleaseScript(id);
    }
}

int BML_CDECL CloseScript(ContextId ctx, Id id) {
    return Access(
        ctx,
        [&] {
            ScriptToken token;
            return Lookup(ctx, id, token) ? ReleaseScript(id) : BML_ERROR_INVALID_HANDLE;
        },
        Runtime::Access::Release);
}

int BML_CDECL CreateScript(ContextId ctx, const Request *request, int32_t priority, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    if (!request || request->StructSize < sizeof(Request))
        return BML_ERROR_INVALID_PARAMETER;
    return NamedBlocks::Run(ctx, [&](ModContext &host, bool) {
        DrainIfReady();
        if (executionDepth || GraphRuntime::Editing())
            return BML_ERROR_BUSY;
        Mutation guard;
        auto s = std::make_shared<SceneScript>(host.GetCKContext(), ctx);
        if (int rc = Prepare(host, *request, *s, false, true))
            return rc;
        s->locals.Capture(*s);
        auto *n = s->block.bb;
        n->SetType(CKBEHAVIORTYPE_SCRIPT);
        n->SetPriority(priority);
        n->Activate(FALSE, FALSE);
        Id id{};
        if (int rc = Store(ctx, ScriptToken{}, &id))
            return rc;
        Borrow token{ctx, id};
        scripts.emplace(id, s);
        auto *api = GraphRuntime::Api();
        if (int rc = api->Open(ctx, n, &s->links))
            return rc;
        int rc = Runtime::Guard([&] { return Member::ConnectChildren(s->links, *s); });
        if (int err = api->Finish(ctx, s->links, rc))
            return err;
        auto *parent = Resolve(host, s->owner);
        if (!parent || !s->block.Valid() || parent->AddScript(n) != CK_OK || !s->Root())
            return BML_ERROR_INVALID_OWNER;
        n->Activate(FALSE, FALSE);
        *out = std::exchange(token.id, 0);
        return BML_OK;
    });
}

template <int action> int BML_CDECL ChangeScript(ContextId ctx, Id id) {
    return NamedBlocks::Run(ctx, [&](ModContext &, bool) {
        DrainIfReady();
        auto *n = ScriptRoot(ctx, id);
        if (!n)
            return BML_ERROR_INVALID_HANDLE;
        if (executionDepth || GraphRuntime::Editing())
            return BML_ERROR_BUSY;
        Mutation guard;
        auto s = scripts.at(id);
        const bool enter = action && (action == 2 || !s->started || !n->IsActive());
        n->Activate(action != 0, action == 2);
        if (!s->Root())
            return BML_ERROR_OBJECT_INVALID;
        if (enter && n->GetInputCount())
            n->ActivateInput(s->entry);
        if (action)
            s->started = true;
        return BML_OK;
    });
}

int BML_CDECL InspectScript(ContextId ctx, Id id, uint32_t mode, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return Access(ctx, [&] {
        auto *n = ScriptRoot(ctx, id);
        return n ? Inspect(ctx, Object(n), mode, out) : BML_ERROR_INVALID_HANDLE;
    });
}
