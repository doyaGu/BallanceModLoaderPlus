static const ScriptFunction kTimerEventMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BML::ScriptTimerEventView, IsValid), asCALL_THISCALL},
    {"int get_Id() const", asMETHOD(BML::ScriptTimerEventView, GetId), asCALL_THISCALL},
    {"string get_Name() const", BML_AS_GENERIC_METHOD(&BML::ScriptTimerEventView::GetName), asCALL_GENERIC},
    {"int get_State() const", asMETHOD(BML::ScriptTimerEventView, GetState), asCALL_THISCALL},
    {"int get_Type() const", asMETHOD(BML::ScriptTimerEventView, GetType), asCALL_THISCALL},
    {"int get_TimeBase() const", asMETHOD(BML::ScriptTimerEventView, GetTimeBase), asCALL_THISCALL},
    {"int get_CompletedIterations() const", asMETHOD(BML::ScriptTimerEventView, GetCompletedIterations), asCALL_THISCALL},
    {"int get_RemainingIterations() const", asMETHOD(BML::ScriptTimerEventView, GetRemainingIterations), asCALL_THISCALL},
    {"float get_Progress() const", asMETHOD(BML::ScriptTimerEventView, GetProgress), asCALL_THISCALL},
};

static const ScriptFunction kDataShareEventMethods[] = {
    {"bool get_Exists() const", asMETHOD(BML::ScriptDataShareEventView, Exists), asCALL_THISCALL},
    {"string get_Key() const", BML_AS_GENERIC_METHOD(&BML::ScriptDataShareEventView::GetKey), asCALL_GENERIC},
    {"int get_Type() const", asMETHOD(BML::ScriptDataShareEventView, GetType), asCALL_THISCALL},
    {"string get_StringValue() const", BML_AS_GENERIC_METHOD(&BML::ScriptDataShareEventView::GetString), asCALL_GENERIC},
    {"bool get_BoolValue() const", asMETHOD(BML::ScriptDataShareEventView, GetBool), asCALL_THISCALL},
    {"int get_IntValue() const", asMETHOD(BML::ScriptDataShareEventView, GetInt), asCALL_THISCALL},
    {"float get_FloatValue() const", asMETHOD(BML::ScriptDataShareEventView, GetFloat), asCALL_THISCALL},
};

static const ScriptFunction kHookBlockEventMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BMLAS_HookBlockEvent, IsValid), asCALL_THISCALL},
    {"int get_BlockId() const", asMETHOD(BMLAS_HookBlockEvent, GetBlockId), asCALL_THISCALL},
    {"string get_BlockName() const", BML_AS_GENERIC_METHOD(&BMLAS_HookBlockEvent::GetBlockName), asCALL_GENERIC},
    {"float get_DeltaTime() const", asMETHOD(BMLAS_HookBlockEvent, GetDeltaTime), asCALL_THISCALL},
    {"int get_InputCount() const", asMETHOD(BMLAS_HookBlockEvent, GetInputCount), asCALL_THISCALL},
    {"int get_OutputCount() const", asMETHOD(BMLAS_HookBlockEvent, GetOutputCount), asCALL_THISCALL},
    {"CKBehavior@ BorrowBlock() const", asMETHOD(BMLAS_HookBlockEvent, BorrowBlock), asCALL_THISCALL},
    {"CKBehavior@ BorrowOwnerScript() const", asMETHOD(BMLAS_HookBlockEvent, BorrowOwnerScript), asCALL_THISCALL},
    {"bool ActivateOutput(int index) const", asMETHOD(BMLAS_HookBlockEvent, ActivateOutput), asCALL_THISCALL},
    {"void ActivateAllOutputs() const", asMETHOD(BMLAS_HookBlockEvent, ActivateAllOutputs), asCALL_THISCALL},
};

static const ScriptFunction kRenderEventMethods[] = {
    {"int get_Flags() const", asMETHOD(BML::ScriptRenderEventView, GetFlags), asCALL_THISCALL},
    {"int GetFlags() const", asMETHOD(BML::ScriptRenderEventView, GetFlags), asCALL_THISCALL},
};

static const ScriptFunction kCheatEventMethods[] = {
    {"bool get_Enabled() const", asMETHOD(BML::ScriptCheatEventView, GetEnabled), asCALL_THISCALL},
    {"bool IsEnabled() const", asMETHOD(BML::ScriptCheatEventView, IsEnabled), asCALL_THISCALL},
};

static const ScriptFunction kLoadObjectEventMethods[] = {
    {"string get_Filename() const", BML_AS_GENERIC_METHOD(&BML::ScriptLoadObjectEventView::GetFilename), asCALL_GENERIC},
    {"bool get_IsMap() const", asMETHOD(BML::ScriptLoadObjectEventView, IsMap), asCALL_THISCALL},
    {"string get_MasterName() const", BML_AS_GENERIC_METHOD(&BML::ScriptLoadObjectEventView::GetMasterName), asCALL_GENERIC},
    {"int get_FilterClass() const", asMETHOD(BML::ScriptLoadObjectEventView, GetFilterClass), asCALL_THISCALL},
    {"bool get_AddToScene() const", asMETHOD(BML::ScriptLoadObjectEventView, GetAddToScene), asCALL_THISCALL},
    {"bool get_ReuseMeshes() const", asMETHOD(BML::ScriptLoadObjectEventView, GetReuseMeshes), asCALL_THISCALL},
    {"bool get_ReuseMaterials() const", asMETHOD(BML::ScriptLoadObjectEventView, GetReuseMaterials), asCALL_THISCALL},
    {"bool get_IsDynamic() const", asMETHOD(BML::ScriptLoadObjectEventView, IsDynamic), asCALL_THISCALL},
    {"int get_ObjectCount() const", asMETHOD(BML::ScriptLoadObjectEventView, GetObjectCount), asCALL_THISCALL},
    {"int GetObjectId(int index) const", asMETHOD(BML::ScriptLoadObjectEventView, GetObjectId), asCALL_THISCALL},
    {"CKObject@ BorrowObject(int index) const", asMETHOD(BML::ScriptLoadObjectEventView, BorrowObject), asCALL_THISCALL},
    {"CKObject@ BorrowMasterObject() const", asMETHOD(BML::ScriptLoadObjectEventView, BorrowMasterObject), asCALL_THISCALL},
};

static const ScriptFunction kLoadScriptEventMethods[] = {
    {"string get_Filename() const", BML_AS_GENERIC_METHOD(&BML::ScriptLoadScriptEventView::GetFilename), asCALL_GENERIC},
    {"int get_ScriptId() const", asMETHOD(BML::ScriptLoadScriptEventView, GetScriptId), asCALL_THISCALL},
    {"CKBehavior@ BorrowScript() const", asMETHOD(BML::ScriptLoadScriptEventView, BorrowScript), asCALL_THISCALL},
};

static const ScriptFunction kCommandEventMethods[] = {
    {"CommandEventPhase get_Phase() const", asMETHOD(BML::ScriptCommandEventView, GetPhase), asCALL_THISCALL},
    {"bool get_IsPre() const", asMETHOD(BML::ScriptCommandEventView, IsPre), asCALL_THISCALL},
    {"bool get_IsPost() const", asMETHOD(BML::ScriptCommandEventView, IsPost), asCALL_THISCALL},
    {"bool get_IsExecute() const", asMETHOD(BML::ScriptCommandEventView, IsExecute), asCALL_THISCALL},
    {"bool get_IsComplete() const", asMETHOD(BML::ScriptCommandEventView, IsComplete), asCALL_THISCALL},
    {"string get_CommandName() const", BML_AS_GENERIC_METHOD(&BML::ScriptCommandEventView::GetCommandName), asCALL_GENERIC},
    {"int get_ArgCount() const", asMETHOD(BML::ScriptCommandEventView, GetArgCount), asCALL_THISCALL},
    {"string GetArg(int index) const", BML_AS_GENERIC_METHOD(&BML::ScriptCommandEventView::GetArg), asCALL_GENERIC},
    {"string get_ArgsText() const", BML_AS_GENERIC_METHOD(&BML::ScriptCommandEventView::GetArgsText), asCALL_GENERIC},
    {"bool get_IsCheat() const", asMETHOD(BML::ScriptCommandEventView, IsCheat), asCALL_THISCALL},
};

static const ScriptFunction kPhysicalizeEventMethods[] = {
    {"int get_TargetId() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetTargetId), asCALL_THISCALL},
    {"string get_TargetName() const", BML_AS_GENERIC_METHOD(&BML::ScriptPhysicalizeEventView::GetTargetName), asCALL_GENERIC},
    {"CK3dEntity@ BorrowTarget() const", asMETHOD(BML::ScriptPhysicalizeEventView, BorrowTarget), asCALL_THISCALL},
    {"bool get_Fixed() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetFixed), asCALL_THISCALL},
    {"float get_Friction() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetFriction), asCALL_THISCALL},
    {"float get_Elasticity() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetElasticity), asCALL_THISCALL},
    {"float get_Mass() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetMass), asCALL_THISCALL},
    {"string get_CollisionGroup() const", BML_AS_GENERIC_METHOD(&BML::ScriptPhysicalizeEventView::GetCollisionGroup), asCALL_GENERIC},
    {"bool get_StartFrozen() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetStartFrozen), asCALL_THISCALL},
    {"bool get_EnableCollision() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetEnableCollision), asCALL_THISCALL},
    {"bool get_AutoCalcMassCenter() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetAutoCalcMassCenter), asCALL_THISCALL},
    {"float get_LinearDamp() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetLinearDamp), asCALL_THISCALL},
    {"float get_RotDamp() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetRotDamp), asCALL_THISCALL},
    {"string get_CollisionSurface() const", BML_AS_GENERIC_METHOD(&BML::ScriptPhysicalizeEventView::GetCollisionSurface), asCALL_GENERIC},
    {"float get_MassCenterX() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetMassCenterX), asCALL_THISCALL},
    {"float get_MassCenterY() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetMassCenterY), asCALL_THISCALL},
    {"float get_MassCenterZ() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetMassCenterZ), asCALL_THISCALL},
    {"VxVector get_MassCenter() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetMassCenter), asCALL_THISCALL},
    {"int get_ConvexCount() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetConvexCount), asCALL_THISCALL},
    {"CKMesh@ BorrowConvexMesh(int index) const", asMETHOD(BML::ScriptPhysicalizeEventView, BorrowConvexMesh), asCALL_THISCALL},
    {"int get_BallCount() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetBallCount), asCALL_THISCALL},
    {"VxVector GetBallCenter(int index) const", asMETHOD(BML::ScriptPhysicalizeEventView, GetBallCenter), asCALL_THISCALL},
    {"float GetBallRadius(int index) const", asMETHOD(BML::ScriptPhysicalizeEventView, GetBallRadius), asCALL_THISCALL},
    {"int get_ConcaveCount() const", asMETHOD(BML::ScriptPhysicalizeEventView, GetConcaveCount), asCALL_THISCALL},
    {"CKMesh@ BorrowConcaveMesh(int index) const", asMETHOD(BML::ScriptPhysicalizeEventView, BorrowConcaveMesh), asCALL_THISCALL},
};

static const ScriptFunction kObjectEventMethods[] = {
    {"int get_TargetId() const", asMETHOD(BML::ScriptObjectEventView, GetTargetId), asCALL_THISCALL},
    {"string get_TargetName() const", BML_AS_GENERIC_METHOD(&BML::ScriptObjectEventView::GetTargetName), asCALL_GENERIC},
    {"CK3dEntity@ BorrowTarget() const", asMETHOD(BML::ScriptObjectEventView, BorrowTarget), asCALL_THISCALL},
};
