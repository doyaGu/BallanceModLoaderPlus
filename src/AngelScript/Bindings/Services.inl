static BML::ScriptStateBag *BMLAS_CreateStateBag() {
    BML::ScriptStateBag *bag = new (std::nothrow) BML::ScriptStateBag();
    if (!bag)
        BMLAS_SetActiveContextException("Out of memory creating BML::StateBag.");
    return bag;
}

static BML::ScriptCommandRef *BMLAS_ContextRegisterCommandDelegate(
    const BML::ScriptModContextView *context,
    const BMLAS_CommandDefinition &definition,
    asIScriptFunction *execute,
    asIScriptFunction *complete) {
    return context ? context->RegisterCommand(definition, execute, complete) : nullptr;
}

static BML::ScriptDataShareRequestRef *BMLAS_ContextRequestDataShareDelegate(
    const BML::ScriptModContextView *context,
    const std::string &key,
    int type,
    asIScriptFunction *callback,
    const std::string &name) {
    return context ? context->RequestDataShare(key, type, callback, name) : nullptr;
}

static BML::ScriptHookBlockRef *BMLAS_Hook_Create(CKBehavior *ownerScript,
                                                  asIScriptFunction *callback,
                                                  const std::string &name,
                                                  int inputCount,
                                                  int outputCount) {
    BML::ScriptMod *owner = BMLAS_CurrentScriptMod();
    return owner ? owner->CreateScriptHookBlock(ownerScript, callback, name, inputCount, outputCount) : nullptr;
}

static BML::ScriptHookBlockRef *BMLAS_Hook_InsertAfter(CKBehavior *ownerScript,
                                                       CKBehavior *source,
                                                       asIScriptFunction *callback,
                                                       const std::string &name,
                                                       int sourceOutput,
                                                       int targetInput) {
    BML::ScriptMod *owner = BMLAS_CurrentScriptMod();
    return owner ? owner->InsertScriptHookBlockAfter(ownerScript, source, callback, name, sourceOutput, targetInput) : nullptr;
}

static BML::ScriptHookBlockRef *BMLAS_Hook_InsertBefore(CKBehavior *ownerScript,
                                                        CKBehavior *target,
                                                        asIScriptFunction *callback,
                                                        const std::string &name,
                                                        int sourceOutput,
                                                        int targetInput) {
    BML::ScriptMod *owner = BMLAS_CurrentScriptMod();
    return owner ? owner->InsertScriptHookBlockBefore(ownerScript, target, callback, name, sourceOutput, targetInput) : nullptr;
}

static BML::ScriptHookBlockRef *BMLAS_Hook_InsertBetween(CKBehavior *ownerScript,
                                                         CKBehavior *source,
                                                         CKBehavior *target,
                                                         asIScriptFunction *callback,
                                                         const std::string &name,
                                                         int sourceOutput,
                                                         int targetInput) {
    BML::ScriptMod *owner = BMLAS_CurrentScriptMod();
    return owner ? owner->InsertScriptHookBlockBetween(ownerScript, source, target, callback, name, sourceOutput, targetInput) : nullptr;
}

static void BMLAS_HookBlockRefSetEnabled(BML::ScriptHookBlockRef *self, bool enabled) {
    if (self)
        self->SetEnabled(enabled);
}

static void BMLAS_HookBlockRefSetAutoActivateOutputs(BML::ScriptHookBlockRef *self, bool enabled) {
    if (self)
        self->SetAutoActivateOutputs(enabled);
}

BML::ScriptCommandCompletion *BMLAS_CreateInvalidCommandCompletion() {
    static BML::ScriptCommandCompletion invalidList;
    return &invalidList;
}

void BMLAS_ReleaseCommandCompletion(BML::ScriptCommandCompletion *) {}

BML::ScriptMenuPageFrame *BMLAS_CreateInvalidMenuPageFrame() {
    static BML::ScriptMenuPageFrame invalidFrame;
    return &invalidFrame;
}

void BMLAS_ReleaseMenuPageFrame(BML::ScriptMenuPageFrame *) {}

static const ScriptFunction kStateBagMethods[] = {
    {"bool Has(const string &in key) const", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::Has), asCALL_GENERIC},
    {"bool Remove(const string &in key)", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::Remove), asCALL_GENERIC},
    {"void Clear()", asMETHOD(BML::ScriptStateBag, Clear), asCALL_THISCALL},
    {"int get_Count() const", asMETHOD(BML::ScriptStateBag, GetCount), asCALL_THISCALL},
    {"int GetCount() const", asMETHOD(BML::ScriptStateBag, GetCount), asCALL_THISCALL},
    {"bool get_IsReloadState() const", asMETHOD(BML::ScriptStateBag, IsReloadState), asCALL_THISCALL},
    {"bool IsReloadState() const", asMETHOD(BML::ScriptStateBag, IsReloadState), asCALL_THISCALL},
    {"string GetKey(int index) const", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::GetKey), asCALL_GENERIC},
    {"StateValueType GetType(const string &in key) const", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::GetType), asCALL_GENERIC},
    {"void SetBool(const string &in key, bool value)", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::SetBool), asCALL_GENERIC},
    {"bool GetBool(const string &in key, bool defaultValue = false) const", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::GetBool), asCALL_GENERIC},
    {"void SetInt(const string &in key, int value)", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::SetInt), asCALL_GENERIC},
    {"int GetInt(const string &in key, int defaultValue = 0) const", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::GetInt), asCALL_GENERIC},
    {"void SetFloat(const string &in key, float value)", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::SetFloat), asCALL_GENERIC},
    {"float GetFloat(const string &in key, float defaultValue = 0.0f) const", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::GetFloat), asCALL_GENERIC},
    {"void SetString(const string &in key, const string &in value)", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::SetString), asCALL_GENERIC},
    {"string GetString(const string &in key, const string &in defaultValue = \"\") const", BML_AS_GENERIC_METHOD(&BML::ScriptStateBag::GetString), asCALL_GENERIC},
};

static const ScriptFunction kTimerRefMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BML::ScriptTimerRef, IsValid), asCALL_THISCALL},
    {"bool IsValid() const", asMETHOD(BML::ScriptTimerRef, IsValid), asCALL_THISCALL},
    {"int get_Id() const", asMETHOD(BML::ScriptTimerRef, GetId), asCALL_THISCALL},
    {"string get_Name() const", BML_AS_GENERIC_METHOD(&BML::ScriptTimerRef::GetName), asCALL_GENERIC},
    {"int get_State() const", asMETHOD(BML::ScriptTimerRef, GetState), asCALL_THISCALL},
    {"int get_CompletedIterations() const", asMETHOD(BML::ScriptTimerRef, GetCompletedIterations), asCALL_THISCALL},
    {"int get_RemainingIterations() const", asMETHOD(BML::ScriptTimerRef, GetRemainingIterations), asCALL_THISCALL},
    {"float get_Progress() const", asMETHOD(BML::ScriptTimerRef, GetProgress), asCALL_THISCALL},
    {"void Pause()", asMETHOD(BML::ScriptTimerRef, Pause), asCALL_THISCALL},
    {"void Resume()", asMETHOD(BML::ScriptTimerRef, Resume), asCALL_THISCALL},
    {"void Cancel()", asMETHOD(BML::ScriptTimerRef, Cancel), asCALL_THISCALL},
};

static const ScriptFunction kDataShareRequestRefMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BML::ScriptDataShareRequestRef, IsValid), asCALL_THISCALL},
    {"string get_Key() const", BML_AS_GENERIC_METHOD(&BML::ScriptDataShareRequestRef::GetKey), asCALL_GENERIC},
    {"int get_Type() const", asMETHOD(BML::ScriptDataShareRequestRef, GetType), asCALL_THISCALL},
    {"bool Cancel()", asMETHOD(BML::ScriptDataShareRequestRef, Cancel), asCALL_THISCALL},
};

static const ScriptFunction kImcRequestRefMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BML::ScriptImcRequestRef, IsValid), asCALL_THISCALL},
    {"bool get_IsComplete() const", asMETHOD(BML::ScriptImcRequestRef, IsComplete), asCALL_THISCALL},
    {"int get_Status() const", asMETHOD(BML::ScriptImcRequestRef, GetStatus), asCALL_THISCALL},
    {"int Cancel()", asMETHOD(BML::ScriptImcRequestRef, Cancel), asCALL_THISCALL},
};

static const ScriptFunction kImcSubscriptionRefMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BML::ScriptImcSubscriptionRef, IsValid), asCALL_THISCALL},
    {"int get_Status() const", asMETHOD(BML::ScriptImcSubscriptionRef, GetStatus), asCALL_THISCALL},
    {"int GetDroppedCount(uint64 &out count) const", asMETHOD(BML::ScriptImcSubscriptionRef, GetDroppedCount), asCALL_THISCALL},
    {"int Cancel()", asMETHOD(BML::ScriptImcSubscriptionRef, Cancel), asCALL_THISCALL},
};

static const ScriptFunction kHookBlockRefMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BML::ScriptHookBlockRef, IsValid), asCALL_THISCALL},
    {"bool get_IsInstalled() const", asMETHOD(BML::ScriptHookBlockRef, IsInstalled), asCALL_THISCALL},
    {"bool get_Enabled() const", asMETHOD(BML::ScriptHookBlockRef, IsEnabled), asCALL_THISCALL},
    {"void set_Enabled(bool enabled)", asFUNCTION(BMLAS_HookBlockRefSetEnabled), asCALL_CDECL_OBJFIRST},
    {"bool SetEnabled(bool enabled)", asMETHOD(BML::ScriptHookBlockRef, SetEnabled), asCALL_THISCALL},
    {"bool get_AutoActivateOutputs() const", asMETHOD(BML::ScriptHookBlockRef, GetAutoActivateOutputs), asCALL_THISCALL},
    {"void set_AutoActivateOutputs(bool enabled)", asFUNCTION(BMLAS_HookBlockRefSetAutoActivateOutputs), asCALL_CDECL_OBJFIRST},
    {"bool SetAutoActivateOutputs(bool enabled)", asMETHOD(BML::ScriptHookBlockRef, SetAutoActivateOutputs), asCALL_THISCALL},
    {"int get_BlockId() const", asMETHOD(BML::ScriptHookBlockRef, GetBlockId), asCALL_THISCALL},
    {"string get_Name() const", BML_AS_GENERIC_METHOD(&BML::ScriptHookBlockRef::GetName), asCALL_GENERIC},
    {"CKBehavior@ BorrowBlock() const", asMETHOD(BML::ScriptHookBlockRef, BorrowBlock), asCALL_THISCALL},
    {"CKBehavior@ BorrowOwnerScript() const", asMETHOD(BML::ScriptHookBlockRef, BorrowOwnerScript), asCALL_THISCALL},
    {"bool Uninstall()", asMETHOD(BML::ScriptHookBlockRef, Uninstall), asCALL_THISCALL},
};

static const ScriptFunction kCommandCompletionMethods[] = {
    {"void Add(const string &in value) const", BML_AS_GENERIC_METHOD(&BML::ScriptCommandCompletion::Add), asCALL_GENERIC},
    {"int get_Count() const", asMETHOD(BML::ScriptCommandCompletion, GetCount), asCALL_THISCALL},
    {"string At(int index) const", BML_AS_GENERIC_METHOD(&BML::ScriptCommandCompletion::At), asCALL_GENERIC},
};

static const ScriptFunction kCommandRefMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BML::ScriptCommandRef, IsValid), asCALL_THISCALL},
    {"string get_Name() const", BML_AS_GENERIC_METHOD(&BML::ScriptCommandRef::GetName), asCALL_GENERIC},
    {"string get_Alias() const", BML_AS_GENERIC_METHOD(&BML::ScriptCommandRef::GetAlias), asCALL_GENERIC},
    {"bool get_IsCheat() const", asMETHOD(BML::ScriptCommandRef, IsCheat), asCALL_THISCALL},
    {"bool get_IsEnabled() const", asMETHOD(BML::ScriptCommandRef, IsEnabled), asCALL_THISCALL},
    {"bool SetEnabled(bool enabled)", asMETHOD(BML::ScriptCommandRef, SetEnabled), asCALL_THISCALL},
    {"bool Unregister()", asMETHOD(BML::ScriptCommandRef, Unregister), asCALL_THISCALL},
};

static const ScriptFunction kMenuPageFrameMethods[] = {
    {"bool Push(const string &in id)", BML_AS_GENERIC_METHOD(&BML::ScriptMenuPageFrame::Push), asCALL_GENERIC},
    {"bool Replace(const string &in id)", BML_AS_GENERIC_METHOD(&BML::ScriptMenuPageFrame::Replace), asCALL_GENERIC},
    {"void Back()", asMETHOD(BML::ScriptMenuPageFrame, Back), asCALL_THISCALL},
    {"void Close()", asMETHOD(BML::ScriptMenuPageFrame, Close), asCALL_THISCALL},
};

static const ScriptFunction kMenuPageRefMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BML::ScriptMenuPageRef, IsValid), asCALL_THISCALL},
    {"string get_Id() const", BML_AS_GENERIC_METHOD(&BML::ScriptMenuPageRef::GetId), asCALL_GENERIC},
    {"bool Unregister()", asMETHOD(BML::ScriptMenuPageRef, Unregister), asCALL_THISCALL},
};

static const ScriptFunction kHookFunctions[] = {
    {"HookBlockRef@ Create(CKBehavior@ ownerScript, HookBlockCallback@+ callback, const string &in name = \"\", int inputCount = 1, int outputCount = 1)", BML_AS_GENERIC_FUNCTION(&BMLAS_Hook_Create), asCALL_GENERIC},
    {"HookBlockRef@ InsertAfter(CKBehavior@ ownerScript, CKBehavior@ source, HookBlockCallback@+ callback, const string &in name = \"\", int sourceOutput = 0, int targetInput = -1)", BML_AS_GENERIC_FUNCTION(&BMLAS_Hook_InsertAfter), asCALL_GENERIC},
    {"HookBlockRef@ InsertBefore(CKBehavior@ ownerScript, CKBehavior@ target, HookBlockCallback@+ callback, const string &in name = \"\", int sourceOutput = -1, int targetInput = 0)", BML_AS_GENERIC_FUNCTION(&BMLAS_Hook_InsertBefore), asCALL_GENERIC},
    {"HookBlockRef@ InsertBetween(CKBehavior@ ownerScript, CKBehavior@ source, CKBehavior@ target, HookBlockCallback@+ callback, const string &in name = \"\", int sourceOutput = 0, int targetInput = 0)", BML_AS_GENERIC_FUNCTION(&BMLAS_Hook_InsertBetween), asCALL_GENERIC},
};
