class BMLAS_ModRef {
private:
    struct DependencyInfo {
        bool Valid = false;
        std::string Id;
        int Major = 0;
        int Minor = 0;
        int Patch = 0;
        bool Optional = false;
    };

public:
    explicit BMLAS_ModRef(std::string id) : m_Id(std::move(id)) {}

    void AddRef() { ++m_RefCount; }

    void Release() {
        if (--m_RefCount == 0)
            delete this;
    }

    std::string GetId() const { return m_Id; }

    std::string GetName() const {
        IMod *mod = Resolve();
        return mod ? mod->GetName() : "";
    }

    std::string GetVersion() const {
        IMod *mod = Resolve();
        return mod ? mod->GetVersion() : "";
    }

    std::string GetAuthor() const {
        IMod *mod = Resolve();
        return mod ? mod->GetAuthor() : "";
    }

    std::string GetDescription() const {
        IMod *mod = Resolve();
        return mod ? mod->GetDescription() : "";
    }

    std::string GetBMLVersion() const {
        IMod *mod = Resolve();
        return mod ? mod->GetBMLVersion().ToString() : "";
    }

    int GetBMLVersionMajor() const {
        IMod *mod = Resolve();
        return mod ? mod->GetBMLVersion().major : 0;
    }

    int GetBMLVersionMinor() const {
        IMod *mod = Resolve();
        return mod ? mod->GetBMLVersion().minor : 0;
    }

    int GetBMLVersionPatch() const {
        IMod *mod = Resolve();
        return mod ? mod->GetBMLVersion().patch : 0;
    }

    int GetKind() const {
        IMod *mod = Resolve();
        if (!mod)
            return 0; // MOD_KIND_UNKNOWN
        return dynamic_cast<BML::ScriptMod *>(mod) ? 2 : 1; // script : native
    }

    int GetState() const {
        IMod *mod = Resolve();
        if (!mod)
            return 0; // MOD_STATE_NOT_FOUND
        if (const auto *scriptMod = dynamic_cast<BML::ScriptMod *>(mod)) {
            if (scriptMod->IsFailed())
                return 3; // MOD_STATE_FAILED
            return scriptMod->IsLoaded() ? 2 : 1; // loaded : registered
        }
        return 2; // native mods are loaded while registered
    }

    bool IsValid() const { return Resolve() != nullptr; }

    bool IsScript() const {
        return GetKind() == 2; // MOD_KIND_SCRIPT
    }

    bool IsFailed() const {
        return GetState() == 3; // MOD_STATE_FAILED
    }

    int CheckDependencies() const {
        ModContext *ctx = nullptr;
        IMod *mod = Resolve(&ctx);
        return ctx && mod ? ctx->CheckDependencies(mod) : 0;
    }

    int GetDependencyCount() const {
        ModContext *ctx = nullptr;
        IMod *mod = Resolve(&ctx);
        return ctx && mod ? ctx->GetDependencyCount(mod) : -1;
    }

    std::string GetDependencyId(int index) const {
        DependencyInfo info = GetDependencyInfo(index);
        return info.Valid ? info.Id : "";
    }

    std::string GetDependencyVersion(int index) const {
        DependencyInfo info = GetDependencyInfo(index);
        if (!info.Valid)
            return "";
        return std::to_string(info.Major) + "." +
               std::to_string(info.Minor) + "." +
               std::to_string(info.Patch);
    }

    int GetDependencyVersionMajor(int index) const {
        DependencyInfo info = GetDependencyInfo(index);
        return info.Valid ? info.Major : 0;
    }

    int GetDependencyVersionMinor(int index) const {
        DependencyInfo info = GetDependencyInfo(index);
        return info.Valid ? info.Minor : 0;
    }

    int GetDependencyVersionPatch(int index) const {
        DependencyInfo info = GetDependencyInfo(index);
        return info.Valid ? info.Patch : 0;
    }

    bool IsDependencyOptional(int index) const {
        DependencyInfo info = GetDependencyInfo(index);
        return info.Valid && info.Optional;
    }

    std::string GetDiagnostic() const {
        if (const auto *scriptMod = dynamic_cast<BML::ScriptMod *>(Resolve()))
            return scriptMod->GetLastDiagnostic();
        return {};
    }

private:
    IMod *Resolve() const {
        return Resolve(nullptr);
    }

    IMod *Resolve(ModContext **outContext) const {
        ModContext *ctx = nullptr;
        if (!RequireContext(ctx))
            return nullptr;
        if (outContext)
            *outContext = ctx;
        return ctx->FindMod(m_Id.c_str());
    }

    DependencyInfo GetDependencyInfo(int index) const {
        DependencyInfo info;
        ModContext *ctx = nullptr;
        IMod *mod = Resolve(&ctx);
        if (!ctx || !mod)
            return info;

        char dependencyId[256] = {};
        int major = 0;
        int minor = 0;
        int patch = 0;
        int optional = 0;
        const int status = ctx->GetDependencyInfo(mod,
                                                  index,
                                                  dependencyId,
                                                  static_cast<int>(sizeof(dependencyId)),
                                                  &major,
                                                  &minor,
                                                  &patch,
                                                  &optional);
        if (status != BML_OK)
            return info;

        info.Valid = true;
        info.Id = dependencyId;
        info.Major = major;
        info.Minor = minor;
        info.Patch = patch;
        info.Optional = optional != 0;
        return info;
    }

    int m_RefCount = 1;
    std::string m_Id;
};

BMLAS_ModRef *BMLAS_FindMod(const std::string &id) {
    ModContext *ctx = nullptr;
    if (!RequireContext(ctx))
        return nullptr;
    IMod *mod = ctx->FindMod(id.c_str());
    return mod ? BMLAS_ReportOutOfMemory(new (std::nothrow) BMLAS_ModRef(mod->GetID()),
                                         "Out of memory creating BML::ModRef.")
               : nullptr;
}

BMLAS_ModRef *BMLAS_GetMod(int index) {
    ModContext *ctx = nullptr;
    if (!RequireContext(ctx))
        return nullptr;
    IMod *mod = ctx->GetMod(index);
    return mod ? BMLAS_ReportOutOfMemory(new (std::nothrow) BMLAS_ModRef(mod->GetID()),
                                         "Out of memory creating BML::ModRef.")
               : nullptr;
}

BMLAS_ModRef *BMLAS_ContextFindMod(BML::ScriptModContextView *view, const std::string &id) {
    return view && view->HasContext() ? BMLAS_FindMod(id) : nullptr;
}

BMLAS_ModRef *BMLAS_ContextGetMod(BML::ScriptModContextView *view, int index) {
    return view && view->HasContext() ? BMLAS_GetMod(index) : nullptr;
}

static const ScriptFunction kModRefMethods[] = {
    {"string get_Id() const", BML_AS_GENERIC_METHOD(&BMLAS_ModRef::GetId), asCALL_GENERIC},
    {"string GetId() const", BML_AS_GENERIC_METHOD(&BMLAS_ModRef::GetId), asCALL_GENERIC},
    {"string get_Name() const", BML_AS_GENERIC_METHOD(&BMLAS_ModRef::GetName), asCALL_GENERIC},
    {"string get_Version() const", BML_AS_GENERIC_METHOD(&BMLAS_ModRef::GetVersion), asCALL_GENERIC},
    {"string get_Author() const", BML_AS_GENERIC_METHOD(&BMLAS_ModRef::GetAuthor), asCALL_GENERIC},
    {"string get_Description() const", BML_AS_GENERIC_METHOD(&BMLAS_ModRef::GetDescription), asCALL_GENERIC},
    {"string get_BMLVersion() const", BML_AS_GENERIC_METHOD(&BMLAS_ModRef::GetBMLVersion), asCALL_GENERIC},
    {"int get_BMLVersionMajor() const", asMETHOD(BMLAS_ModRef, GetBMLVersionMajor), asCALL_THISCALL},
    {"int get_BMLVersionMinor() const", asMETHOD(BMLAS_ModRef, GetBMLVersionMinor), asCALL_THISCALL},
    {"int get_BMLVersionPatch() const", asMETHOD(BMLAS_ModRef, GetBMLVersionPatch), asCALL_THISCALL},
    {"int get_Kind() const", asMETHOD(BMLAS_ModRef, GetKind), asCALL_THISCALL},
    {"int get_State() const", asMETHOD(BMLAS_ModRef, GetState), asCALL_THISCALL},
    {"bool get_IsValid() const", asMETHOD(BMLAS_ModRef, IsValid), asCALL_THISCALL},
    {"bool get_IsScript() const", asMETHOD(BMLAS_ModRef, IsScript), asCALL_THISCALL},
    {"bool get_IsFailed() const", asMETHOD(BMLAS_ModRef, IsFailed), asCALL_THISCALL},
    {"int CheckDependencies() const", asMETHOD(BMLAS_ModRef, CheckDependencies), asCALL_THISCALL},
    {"int GetDependencyCount() const", asMETHOD(BMLAS_ModRef, GetDependencyCount), asCALL_THISCALL},
    {"string GetDependencyId(int index) const", BML_AS_GENERIC_METHOD(&BMLAS_ModRef::GetDependencyId), asCALL_GENERIC},
    {"string GetDependencyVersion(int index) const", BML_AS_GENERIC_METHOD(&BMLAS_ModRef::GetDependencyVersion), asCALL_GENERIC},
    {"int GetDependencyVersionMajor(int index) const", asMETHOD(BMLAS_ModRef, GetDependencyVersionMajor), asCALL_THISCALL},
    {"int GetDependencyVersionMinor(int index) const", asMETHOD(BMLAS_ModRef, GetDependencyVersionMinor), asCALL_THISCALL},
    {"int GetDependencyVersionPatch(int index) const", asMETHOD(BMLAS_ModRef, GetDependencyVersionPatch), asCALL_THISCALL},
    {"bool IsDependencyOptional(int index) const", asMETHOD(BMLAS_ModRef, IsDependencyOptional), asCALL_THISCALL},
    {"string get_Diagnostic() const", BML_AS_GENERIC_METHOD(&BMLAS_ModRef::GetDiagnostic), asCALL_GENERIC},
    {"string GetDiagnostic() const", BML_AS_GENERIC_METHOD(&BMLAS_ModRef::GetDiagnostic), asCALL_GENERIC},
};

static const ScriptFunction kModContextMethods[] = {
    {"ModContext &opAssign(const ModContext &in)", asFUNCTION(BMLAS_AssignModContext), asCALL_CDECL_OBJLAST},
    {"bool get_HasContext() const", asMETHOD(BML::ScriptModContextView, HasContext), asCALL_THISCALL},
    {"bool HasContext() const", asMETHOD(BML::ScriptModContextView, HasContext), asCALL_THISCALL},
    {"string get_ModId() const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetModId), asCALL_GENERIC},
    {"string GetModId() const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetModId), asCALL_GENERIC},
    {"string get_ModName() const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetModName), asCALL_GENERIC},
    {"string GetModName() const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetModName), asCALL_GENERIC},
    {"void LogInfo(const string &in message) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::LogInfo), asCALL_GENERIC},
    {"void LogWarn(const string &in message) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::LogWarn), asCALL_GENERIC},
    {"void LogError(const string &in message) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::LogError), asCALL_GENERIC},
    {"bool get_IsReloading() const", asMETHOD(BML::ScriptModContextView, IsReloading), asCALL_THISCALL},
    {"bool IsReloading() const", asMETHOD(BML::ScriptModContextView, IsReloading), asCALL_THISCALL},
    {"ReloadPhase get_ReloadPhase() const", asMETHOD(BML::ScriptModContextView, GetReloadPhase), asCALL_THISCALL},
    {"ReloadPhase GetReloadPhase() const", asMETHOD(BML::ScriptModContextView, GetReloadPhase), asCALL_THISCALL},
    {"uint get_ReloadAttemptId() const", asMETHOD(BML::ScriptModContextView, GetReloadAttemptId), asCALL_THISCALL},
    {"uint GetReloadAttemptId() const", asMETHOD(BML::ScriptModContextView, GetReloadAttemptId), asCALL_THISCALL},
    {"uint get_ModGeneration() const", asMETHOD(BML::ScriptModContextView, GetModGeneration), asCALL_THISCALL},
    {"uint GetModGeneration() const", asMETHOD(BML::ScriptModContextView, GetModGeneration), asCALL_THISCALL},
    {"uint get_RuntimeGeneration() const", asMETHOD(BML::ScriptModContextView, GetRuntimeGeneration), asCALL_THISCALL},
    {"uint GetRuntimeGeneration() const", asMETHOD(BML::ScriptModContextView, GetRuntimeGeneration), asCALL_THISCALL},
    {"CKContext@ BorrowCKContext() const", asMETHOD(BML::ScriptModContextView, GetCKContext), asCALL_THISCALL},
    {"CKRenderContext@ BorrowRenderContext() const", asMETHOD(BML::ScriptModContextView, GetRenderContext), asCALL_THISCALL},
    {"CKAttributeManager@ BorrowAttributeManager() const", asMETHOD(BML::ScriptModContextView, GetAttributeManager), asCALL_THISCALL},
    {"CKBehaviorManager@ BorrowBehaviorManager() const", asMETHOD(BML::ScriptModContextView, GetBehaviorManager), asCALL_THISCALL},
    {"CKCollisionManager@ BorrowCollisionManager() const", asMETHOD(BML::ScriptModContextView, GetCollisionManager), asCALL_THISCALL},
    {"InputHook@ BorrowInputManager() const", asMETHOD(BML::ScriptModContextView, GetInputManager), asCALL_THISCALL},
    {"CKMessageManager@ BorrowMessageManager() const", asMETHOD(BML::ScriptModContextView, GetMessageManager), asCALL_THISCALL},
    {"CKPathManager@ BorrowPathManager() const", asMETHOD(BML::ScriptModContextView, GetPathManager), asCALL_THISCALL},
    {"CKParameterManager@ BorrowParameterManager() const", asMETHOD(BML::ScriptModContextView, GetParameterManager), asCALL_THISCALL},
    {"CKRenderManager@ BorrowRenderManager() const", asMETHOD(BML::ScriptModContextView, GetRenderManager), asCALL_THISCALL},
    {"CKSoundManager@ BorrowSoundManager() const", asMETHOD(BML::ScriptModContextView, GetSoundManager), asCALL_THISCALL},
    {"CKTimeManager@ BorrowTimeManager() const", asMETHOD(BML::ScriptModContextView, GetTimeManager), asCALL_THISCALL},
    {"bool get_IsInGame() const", asMETHOD(BML::ScriptModContextView, IsInGame), asCALL_THISCALL},
    {"bool GetIsInGame() const", asMETHOD(BML::ScriptModContextView, IsInGame), asCALL_THISCALL},
    {"bool get_IsInLevel() const", asMETHOD(BML::ScriptModContextView, IsInLevel), asCALL_THISCALL},
    {"bool GetIsInLevel() const", asMETHOD(BML::ScriptModContextView, IsInLevel), asCALL_THISCALL},
    {"bool get_IsPaused() const", asMETHOD(BML::ScriptModContextView, IsPaused), asCALL_THISCALL},
    {"bool GetIsPaused() const", asMETHOD(BML::ScriptModContextView, IsPaused), asCALL_THISCALL},
    {"bool get_IsPlaying() const", asMETHOD(BML::ScriptModContextView, IsPlaying), asCALL_THISCALL},
    {"bool GetIsPlaying() const", asMETHOD(BML::ScriptModContextView, IsPlaying), asCALL_THISCALL},
    {"bool get_IsCheatEnabled() const", asMETHOD(BML::ScriptModContextView, IsCheatEnabled), asCALL_THISCALL},
    {"bool GetIsCheatEnabled() const", asMETHOD(BML::ScriptModContextView, IsCheatEnabled), asCALL_THISCALL},
    {"void EnableCheat(bool enable) const", asMETHOD(BML::ScriptModContextView, EnableCheat), asCALL_THISCALL},
    {"void ExitGame() const", asMETHOD(BML::ScriptModContextView, ExitGame), asCALL_THISCALL},
    {"float GetSRScore() const", asMETHOD(BML::ScriptModContextView, GetSRScore), asCALL_THISCALL},
    {"int GetHSScore() const", asMETHOD(BML::ScriptModContextView, GetHSScore), asCALL_THISCALL},
    {"string GetDirectoryUtf8(int type) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetDirectoryUtf8), asCALL_GENERIC},
    {"float GetTimeMs() const", asMETHOD(BML::ScriptModContextView, GetTimeMs), asCALL_THISCALL},
    {"float GetAbsoluteTimeMs() const", asMETHOD(BML::ScriptModContextView, GetAbsoluteTimeMs), asCALL_THISCALL},
    {"float GetDeltaTimeMs() const", asMETHOD(BML::ScriptModContextView, GetDeltaTimeMs), asCALL_THISCALL},
    {"uint GetFrameCount() const", asMETHOD(BML::ScriptModContextView, GetFrameCount), asCALL_THISCALL},
    {"CKDataArray@ BorrowDataArrayByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetArrayByName), asCALL_GENERIC},
    {"CKGroup@ BorrowGroupByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetGroupByName), asCALL_GENERIC},
    {"CKMaterial@ BorrowMaterialByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetMaterialByName), asCALL_GENERIC},
    {"CKMesh@ BorrowMeshByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetMeshByName), asCALL_GENERIC},
    {"CK2dEntity@ Borrow2dEntityByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::Get2dEntityByName), asCALL_GENERIC},
    {"CK3dEntity@ Borrow3dEntityByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::Get3dEntityByName), asCALL_GENERIC},
    {"CK3dObject@ Borrow3dObjectByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::Get3dObjectByName), asCALL_GENERIC},
    {"CKCamera@ BorrowCameraByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetCameraByName), asCALL_GENERIC},
    {"CKTargetCamera@ BorrowTargetCameraByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetTargetCameraByName), asCALL_GENERIC},
    {"CKLight@ BorrowLightByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetLightByName), asCALL_GENERIC},
    {"CKTargetLight@ BorrowTargetLightByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetTargetLightByName), asCALL_GENERIC},
    {"CKSound@ BorrowSoundByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetSoundByName), asCALL_GENERIC},
    {"CKTexture@ BorrowTextureByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetTextureByName), asCALL_GENERIC},
    {"CKBehavior@ BorrowScriptByName(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetScriptByName), asCALL_GENERIC},
    {"TimerRef@ AddTimer(Timer@+ timer) const", asMETHOD(BML::ScriptModContextView, AddTimer), asCALL_THISCALL},
    {"TimerRef@ SetTimeoutTicks(uint delayTicks, TimerCallback@+ callback, const string &in name = \"\") const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::SetTimeoutTicks), asCALL_GENERIC},
    {"TimerRef@ SetTimeout(float delayMs, TimerCallback@+ callback, const string &in name = \"\") const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::SetTimeout), asCALL_GENERIC},
    {"TimerRef@ SetIntervalTicks(uint delayTicks, TimerLoopCallback@+ callback, const string &in name = \"\") const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::SetIntervalTicks), asCALL_GENERIC},
    {"TimerRef@ SetInterval(float delayMs, TimerLoopCallback@+ callback, const string &in name = \"\") const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::SetInterval), asCALL_GENERIC},
    {"CommandRef@ RegisterCommand(Command@+ command) const", asMETHODPR(BML::ScriptModContextView, RegisterCommand, (asIScriptObject *) const, BML::ScriptCommandRef *), asCALL_THISCALL},
    {"CommandRef@ RegisterCommand(const CommandDefinition &in definition, CommandCallback@+ execute, CommandCompletionCallback@+ complete = null) const", asFUNCTION(BMLAS_ContextRegisterCommandDelegate), asCALL_CDECL_OBJFIRST},
    {"bool UnregisterCommand(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::UnregisterCommand), asCALL_GENERIC},
    {"MenuPageRef@ RegisterMenuPage(const MenuPageDefinition &in definition, MenuPageDraw@+ draw, MenuPageEnter@+ enter = null, MenuPageLeave@+ leave = null) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::RegisterMenuPage), asCALL_GENERIC},
    {"bool UnregisterMenuPage(const string &in id) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::UnregisterMenuPage), asCALL_GENERIC},
    {"DataShareRequestRef@ RequestDataShare(DataShareRequest@+ request) const", asMETHODPR(BML::ScriptModContextView, RequestDataShare, (asIScriptObject *) const, BML::ScriptDataShareRequestRef *), asCALL_THISCALL},
    {"DataShareRequestRef@ RequestDataShare(const string &in key, int type, DataShareCallback@+ callback, const string &in name = \"\") const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&BMLAS_ContextRequestDataShareDelegate), asCALL_GENERIC},
    {"int _IsImcRpcAvailable(const string &in route, bool &out available) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::IsImcRpcAvailable), asCALL_GENERIC},
    {"ImcRequestRef@ _CallImc(const string &in route, const string &in requestPayload, const string &in responsePayload, const BML::Detail::ImcRecord &in request, BML::Detail::ImcCompletion@+ callback, uint timeoutMs = 5000) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::CallImc), asCALL_GENERIC},
    {"ImcSubscriptionRef@ _SubscribeImc(const string &in topic, const string &in payload, BML::Detail::ImcTopicCallback@+ callback, uint capacity = 256) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::SubscribeImc), asCALL_GENERIC},
    {"int _PublishImc(const string &in topic, const string &in payload, const BML::Detail::ImcRecord &in message, uint64 &out delivered) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::PublishImc), asCALL_GENERIC},
    {"int _GetImcSubscriberCount(const string &in topic, uint64 &out count) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetImcSubscriberCount), asCALL_GENERIC},
    {"BML::Detail::ImcProviderRef@ _OpenImcProvider() const", asMETHOD(BML::ScriptModContextView, OpenImcProvider), asCALL_THISCALL},
    {"HookBlockRef@ CreateHookBlock(CKBehavior@ ownerScript, HookBlockCallback@+ callback, const string &in name = \"\", int inputCount = 1, int outputCount = 1) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::CreateHookBlock), asCALL_GENERIC},
    {"HookBlockRef@ InsertHookBlockAfter(CKBehavior@ ownerScript, CKBehavior@ source, HookBlockCallback@+ callback, const string &in name = \"\", int sourceOutput = 0, int targetInput = -1) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::InsertHookBlockAfter), asCALL_GENERIC},
    {"HookBlockRef@ InsertHookBlockBefore(CKBehavior@ ownerScript, CKBehavior@ target, HookBlockCallback@+ callback, const string &in name = \"\", int sourceOutput = -1, int targetInput = 0) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::InsertHookBlockBefore), asCALL_GENERIC},
    {"HookBlockRef@ InsertHookBlockBetween(CKBehavior@ ownerScript, CKBehavior@ source, CKBehavior@ target, HookBlockCallback@+ callback, const string &in name = \"\", int sourceOutput = 0, int targetInput = 0) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::InsertHookBlockBetween), asCALL_GENERIC},
    {"bool RegisterBallType(const BallTypeDefinition &in definition) const", asFUNCTION(BMLAS_ContextRegisterBallType), asCALL_CDECL_OBJFIRST},
    {"bool RegisterFloorType(const FloorTypeDefinition &in definition) const", asFUNCTION(BMLAS_ContextRegisterFloorType), asCALL_CDECL_OBJFIRST},
    {"bool RegisterModule(const ModuleBallDefinition &in definition) const", asFUNCTION(BMLAS_ContextRegisterModuleBall), asCALL_CDECL_OBJFIRST},
    {"bool RegisterModule(const ModuleConvexDefinition &in definition) const", asFUNCTION(BMLAS_ContextRegisterModuleConvex), asCALL_CDECL_OBJFIRST},
    {"bool RegisterModule(const TrafoDefinition &in definition) const", asFUNCTION(BMLAS_ContextRegisterTrafo), asCALL_CDECL_OBJFIRST},
    {"bool RegisterModule(const ModuleDefinition &in definition) const", asFUNCTION(BMLAS_ContextRegisterModule), asCALL_CDECL_OBJFIRST},
    {"string GetModRootUtf8() const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetModRootUtf8), asCALL_GENERIC},
    {"string ResolveModPathUtf8(const string &in relativePath) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::ResolveModPathUtf8), asCALL_GENERIC},
    {"bool ModFileExistsUtf8(const string &in relativePath) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::ModFileExistsUtf8), asCALL_GENERIC},
    {"bool ModDirectoryExistsUtf8(const string &in relativePath) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::ModDirectoryExistsUtf8), asCALL_GENERIC},
    {"string ReadModTextFileUtf8(const string &in relativePath, const string &in defaultValue = \"\") const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::ReadModTextFileUtf8), asCALL_GENERIC},
    {"int GetCommandCount() const", asMETHOD(BML::ScriptModContextView, GetCommandCount), asCALL_THISCALL},
    {"string GetCommandName(int index) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetCommandName), asCALL_GENERIC},
    {"string GetCommandAlias(int index) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetCommandAlias), asCALL_GENERIC},
    {"string GetCommandDescription(int index) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetCommandDescription), asCALL_GENERIC},
    {"bool HasCommand(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::HasCommand), asCALL_GENERIC},
    {"bool IsCommandCheat(const string &in name) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::IsCommandCheat), asCALL_GENERIC},
    {"ModRef@ FindMod(const string &in id) const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&BMLAS_ContextFindMod), asCALL_GENERIC},
    {"int GetModCount() const", asMETHOD(BML::ScriptModContextView, GetGlobalModCount), asCALL_THISCALL},
    {"string GetModId(int index) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::GetGlobalModId), asCALL_GENERIC},
    {"ModRef@ GetMod(int index) const", asFUNCTION(BMLAS_ContextGetMod), asCALL_CDECL_OBJFIRST},
    {"Logger@ BorrowLogger() const", asFUNCTION(BMLAS_ContextBorrowLogger), asCALL_CDECL_OBJFIRST},
    {"Config@ BorrowConfig() const", asFUNCTION(BMLAS_ContextBorrowConfig), asCALL_CDECL_OBJFIRST},
    {"void ExecuteCommand(const string &in command) const", BML_AS_GENERIC_METHOD(&BML::ScriptModContextView::ExecuteCommand), asCALL_GENERIC},
    {"void SkipRenderForNextTick() const", asMETHOD(BML::ScriptModContextView, SkipRenderForNextTick), asCALL_THISCALL},
};
