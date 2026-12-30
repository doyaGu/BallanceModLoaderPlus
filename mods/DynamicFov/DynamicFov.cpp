#include "DynamicFov.h"

IMod *BMLEntry(IBML *bml) {
    return new DynamicFov(bml);
}

void BMLExit(IMod *mod) {
    delete mod;
}

void DynamicFov::OnLoad() {
    m_Context = BML::Context(this);
    if (!m_Context.Handle())
        GetLogger()->Warn("DynamicFov could not acquire its Behavior context.");
    GetConfig()->SetCategoryComment("Misc", "Miscellaneous");
    m_Enabled = GetConfig()->GetProperty("Misc", "Enable");
    m_Enabled->SetComment("Enable Dynamic Fov");
    m_Enabled->SetDefaultBoolean(false);
}

void DynamicFov::OnLoadObject(const char *filename, CKBOOL isMap, const char *masterName, CK_CLASSID filterClass,
                              CKBOOL addToScene, CKBOOL reuseMeshes, CKBOOL reuseMaterials, CKBOOL dynamic,
                              XObjectArray *objArray, CKObject *masterObj) {
    if (!strcmp(filename, "3D Entities\\Camera.nmo")) {
        RestoreFov();
        m_InGameCam = {m_Context, m_BML->GetTargetCameraByName("InGameCam")};
    }

    if (!strcmp(filename, "3D Entities\\Gameplay.nmo")) {
        RestoreFov();
        m_CurLevel = {m_Context, m_BML->GetArrayByName("CurrentLevel")};
    }
}

void DynamicFov::OnLoadScript(const char *filename, CKBehavior *script) {
    if (!script || !script->GetName() || std::strcmp(script->GetName(), "Gameplay_Ingame"))
        return;
    auto behavior = m_Context.Behavior();
    auto root = behavior.Inspect(m_Context.Reference(script->GetID()).ValueOr({}));
    if (!root)
        return;
    auto init = root->FindFirst("Init Ingame");
    auto dynamic = root->Next(init.ValueOr({}), "TT Set Dynamic Position");
    m_DynamicPos = dynamic.ValueOr({}).Ref().ValueOr({});
    m_DynamicOutput = m_DynamicPos.Out(1);

    if (m_BallMgrTap.IsValid() && m_IngameScript.Get(m_Context, m_BML->GetCKContext()) == script)
        return;
    RestoreFov();
    if (m_BallMgrTap.IsValid() && !m_BallMgrTap.Close()) {
        GetLogger()->Warn("Could not close the previous BallManager hook.");
        return;
    }
    m_IngameScript = {m_Context, script};
    if (auto manager = root->FindFirst("BallManager")) {
        auto edit = root->Edit();
        edit.Tap(manager->Out(0), [this](BML::HookContext &) { SetInactive(); });
        auto tap = behavior.Commit(edit);
        if (tap)
            m_BallMgrTap = tap.Take();
        else
            GetLogger()->Warn("Could not tap BallManager.");
    }
}

void DynamicFov::RestoreFov() {
    auto *ck = m_BML->GetCKContext();
    float baseline;
    auto *camera = m_InGameCam.Get(m_Context, ck);
    if (camera && m_Adjustment.Restore(camera->GetFov(), baseline))
        camera->SetFov(baseline);
    m_ResetSample = false;
    m_Adjustment = {};
    m_IsActive = false;
    m_WasPaused = false;
}

void DynamicFov::OnUnload() {
    (void)m_BallMgrTap.Close();
    RestoreFov();
}

void DynamicFov::OnProcess() {
    if (!m_Enabled || !m_Enabled->GetBoolean())
        return;
    auto *ck = m_BML->GetCKContext();
    auto *camera = m_InGameCam.Get(m_Context, ck);
    auto *level = m_CurLevel.Get(m_Context, ck);
    auto *script = m_IngameScript.Get(m_Context, ck);
    if (!camera || !level || !script || !m_DynamicOutput.IsValid() ||
        m_BML->Get3dObjectByName("PS_FourFlames_01_Dual")) {
        RestoreFov();
        return;
    }
    if (m_ResetSample) {
        m_IsActive = false;
        m_ResetSample = false;
    }
    if (script->IsActive() && m_DynamicPos.IsActive() && !m_DynamicOutput.IsActive()) {
        auto *ball = CK3dObject::Cast(level->GetElementObject(0, 1));
        auto *rc = m_BML->GetRenderContext();
        if (!ball || ball->IsToBeDeleted() || !rc) {
            m_IsActive = false;
            return;
        }
        VxVector position;
        ball->GetPosition(&position);
        auto *time = m_BML->GetTimeManager();
        const float distance = m_IsActive ? (position - m_LastPos).Magnitude() : 0.0f;
        float fov;
        m_IsActive = m_Adjustment.Update(rc->GetWidth(), rc->GetHeight(), distance,
                                         time ? time->GetLastDeltaTime() : 0.0f,
                                         camera->GetFov(), m_IsActive, fov);
        if (m_IsActive)
            camera->SetFov(fov);
        m_LastPos = position;
    } else if (!m_WasPaused) {
        m_IsActive = false;
    }
    m_WasPaused = m_BML->IsPaused();
}

void DynamicFov::OnModifyConfig(const char *category, const char *key, IProperty *prop) {
    if (m_Enabled && prop == m_Enabled && !m_Enabled->GetBoolean())
        RestoreFov();
}
