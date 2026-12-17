#include "DynamicFov.h"

DynamicFov *g_Mod = nullptr;

IMod *BMLEntry(IBML *bml) {
    g_Mod = new DynamicFov(bml);
    return g_Mod;
}

void BMLExit(IMod *mod) {
    g_Mod = nullptr;
    delete mod;
}

void DynamicFov::OnLoad() {
    auto session = BML::Behavior::Session::Open(reinterpret_cast<uintptr_t>(static_cast<IMod *>(this)));
    if (session)
        m_Behaviors = session.Take();
    else
        GetLogger()->Warn("DynamicFov requires a Behavior session.");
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
        m_InGameCam = {m_Behaviors, m_BML->GetTargetCameraByName("InGameCam")};
    }

    if (!strcmp(filename, "3D Entities\\Gameplay.nmo")) {
        RestoreFov();
        m_CurLevel = {m_Behaviors, m_BML->GetArrayByName("CurrentLevel")};
    }
}

void DynamicFov::OnLoadScript(const char *filename, CKBehavior *script) {
    if (script && script->GetName() && !strcmp(script->GetName(), "Gameplay_Ingame")) {
        RestoreFov();
        m_IngameScript = {m_Behaviors, script};
        CKBehavior *ballMgr = ScriptHelper::FindFirstBB(script, "BallManager");
        if (ballMgr) {
            auto *hook = ExecuteBB::CreateHookBlock(script, [](const CKBehaviorContext *, void *) -> int {
                if (g_Mod)
                    g_Mod->SetInactive();
                return CKBR_OK;
            });
            if (hook)
                ScriptHelper::CreateLink(script, ballMgr, hook);
        }
        CKBehavior *init = ScriptHelper::FindFirstBB(script, "Init Ingame");
        m_DynamicPos = {m_Behaviors, init ? ScriptHelper::FindNextBB(script, init, "TT Set Dynamic Position") : nullptr};
    }
}

void DynamicFov::RestoreFov() {
    auto *ck = m_BML->GetCKContext();
    float baseline;
    auto *camera = m_InGameCam.Get(m_Behaviors, ck);
    if (camera && m_Adjustment.Restore(camera->GetFov(), baseline))
        camera->SetFov(baseline);
    m_ResetSample = false;
    m_Adjustment = {};
    m_IsActive = false;
    m_WasPaused = false;
}

void DynamicFov::OnUnload() {
    RestoreFov();
    m_Behaviors.Reset();
    g_Mod = nullptr;
}

void DynamicFov::OnProcess() {
    if (!m_Enabled || !m_Enabled->GetBoolean())
        return;
    auto *ck = m_BML->GetCKContext();
    auto *camera = m_InGameCam.Get(m_Behaviors, ck);
    auto *level = m_CurLevel.Get(m_Behaviors, ck);
    auto *script = m_IngameScript.Get(m_Behaviors, ck);
    auto *dynamic = m_DynamicPos.Get(m_Behaviors, ck);
    if (!camera || !level || !script || !dynamic || dynamic->GetOutputCount() < 2 ||
        m_BML->Get3dObjectByName("PS_FourFlames_01_Dual")) {
        RestoreFov();
        return;
    }
    if (m_ResetSample) {
        m_IsActive = false;
        m_ResetSample = false;
    }
    if (script->IsActive() && dynamic->IsActive() && !dynamic->IsOutputActive(1)) {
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
