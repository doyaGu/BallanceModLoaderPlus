#pragma once

#include <BML/BMLAll.h>
#include "FovAdjustment.h"
#include <BML/Behavior.hpp>
#include "../Common/CheckedObject.h"

MOD_EXPORT IMod *BMLEntry(IBML *bml);
MOD_EXPORT void BMLExit(IMod *mod);

class DynamicFov : public IMod {
public:
    explicit DynamicFov(IBML *bml) : IMod(bml) {}

    const char *GetID() override { return "DynamicFov"; }
    const char *GetVersion() override { return BML_VERSION; }
    const char *GetName() override { return "Dynamic Fov"; }
    const char *GetAuthor() override { return "Gamepiaynmo"; }
    const char *GetDescription() override { return "Dynamically adjust camera fov according to ball speed."; }
    DECLARE_BML_VERSION;

    void OnLoad() override;
    void OnUnload() override;
    void OnPreResetLevel() override { RestoreFov(); }
    void OnPreExitLevel() override { RestoreFov(); }
    void OnPreNextLevel() override { RestoreFov(); }
    void OnPreEndLevel() override { RestoreFov(); }
    void OnDead() override { RestoreFov(); }
    void OnLoadObject(const char *filename, CKBOOL isMap, const char *masterName, CK_CLASSID filterClass,
                      CKBOOL addToScene, CKBOOL reuseMeshes, CKBOOL reuseMaterials, CKBOOL dynamic,
                      XObjectArray *objArray, CKObject *masterObj) override;
    void OnLoadScript(const char *filename, CKBehavior *script) override;
    void OnProcess() override;
    void OnModifyConfig(const char *category, const char *key, IProperty *prop) override;

    void SetInactive() { m_ResetSample = true; }

private:
    void RestoreFov();
    FovAdjustment m_Adjustment;
    BML::Context m_Context;
    CheckedObject<CKCamera> m_InGameCam;
    CheckedObject<CKDataArray> m_CurLevel;
    CheckedObject<CKBehavior> m_IngameScript;
    BML::NodeRef m_DynamicPos;
    BML::PortRef m_DynamicOutput;
    BML::Patch m_BallMgrTap;
    bool m_ResetSample = false;
    bool m_IsActive = false;
    bool m_WasPaused = false;
    VxVector m_LastPos;

    IProperty *m_Enabled = nullptr;
};