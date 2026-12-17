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
        m_InGameCam = m_BML->GetTargetCameraByName("InGameCam");
        m_CameraId = m_InGameCam ? m_InGameCam->GetID() : 0;
    }

    if (!strcmp(filename, "3D Entities\\Gameplay.nmo")) {
        RestoreFov();
        m_CurLevel = m_BML->GetArrayByName("CurrentLevel");
    }
}

void DynamicFov::OnLoadScript(const char *filename, CKBehavior *script) {
    if (script && script->GetName() && !strcmp(script->GetName(), "Gameplay_Ingame")) {
        RestoreFov();
        m_IngameScript = script;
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
        m_DynamicPos = init ? ScriptHelper::FindNextBB(script, init, "TT Set Dynamic Position") : nullptr;
    }
}

void DynamicFov::RestoreFov() {
    auto *ck = m_BML->GetCKContext();
    float baseline;
    if (ck && m_InGameCam && ck->GetObject(m_CameraId) == m_InGameCam &&
        m_Adjustment.Restore(m_InGameCam->GetFov(), baseline))
        m_InGameCam->SetFov(baseline);
    m_Adjustment = {};
    m_IsActive = false;
    m_WasPaused = false;
}

void DynamicFov::OnUnload() {
    RestoreFov();
    g_Mod = nullptr;
}

void DynamicFov::OnProcess() {
    auto *ck = m_BML->GetCKContext();
    if (!m_Enabled || !m_Enabled->GetBoolean() || !ck || !m_IngameScript || !m_InGameCam ||
        ck->GetObject(m_CameraId) != m_InGameCam || !m_CurLevel || !m_DynamicPos ||
        m_DynamicPos->GetOutputCount() < 2 || m_BML->Get3dObjectByName("PS_FourFlames_01_Dual")) {
        RestoreFov();
        return;
    }

    if (m_IngameScript->IsActive() && m_DynamicPos->IsActive() && !m_DynamicPos->IsOutputActive(1)) {
        auto *ball = static_cast<CK3dObject *>(m_CurLevel->GetElementObject(0, 1));
        auto *rc = m_BML->GetRenderContext();
        if (!ball || !rc) {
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
                                         m_InGameCam->GetFov(), m_IsActive, fov);
        if (m_IsActive)
            m_InGameCam->SetFov(fov);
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
