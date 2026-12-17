#pragma once

#include <vector>

#include <BML/BMLAll.h>
#include <BML/Behavior.hpp>
#include "BallSwitch.h"

MOD_EXPORT IMod *BMLEntry(IBML *bml);
MOD_EXPORT void BMLExit(IMod *mod);

class DualBallControl : public IMod {
public:
    explicit DualBallControl(IBML *bml) : IMod(bml) {}

    const char *GetID() override { return "DualBallControl"; }
    const char *GetVersion() override { return BML_VERSION; }
    const char *GetName() override { return "Dual Ball Control"; }
    const char *GetAuthor() override { return "Zzq_203 & Gamepiaynmo"; }
    const char *GetDescription() override { return "Support loading dual ball maps."; }
    DECLARE_BML_VERSION;

    void OnLoad() override;
    void OnLoadObject(const char *filename, CKBOOL isMap, const char *masterName, CK_CLASSID filterClass,
                      CKBOOL addToScene, CKBOOL reuseMeshes, CKBOOL reuseMaterials, CKBOOL dynamic,
                      XObjectArray *objArray, CKObject *masterObj) override;
    void OnLoadScript(const char *filename, CKBehavior *script) override;

    void OnProcess() override;

    void OnPostLoadLevel() override;
    void OnStartLevel() override;
    void OnBallNavActive() override { m_BallNavActive = true; }
    void OnBallNavInactive() override { m_BallNavActive = false; }
    void OnPreResetLevel() override { CancelSwitch(); }
    void OnPostResetLevel() override;
    void OnPreExitLevel() override { CancelSwitch(); }
    void OnPreNextLevel() override { CancelSwitch(); }
    void OnPreEndLevel() override { CancelSwitch(); }
    void OnPostExitLevel() override { ReleaseLevel(); }
    void OnPostNextLevel() override { ReleaseLevel(); }
    void OnPostEndLevel() override { ReleaseLevel(); }
    void OnUnload() override;
    void OnBallOff() override;

private:
    void OnEditScript_Gameplay_Ingame(CKBehavior *script);
    bool ValidType(int type) const;
    int GetCurrentBallType();
    bool ReleaseDualBall();
    bool PhysicalizeDualBall();
    bool ResetDualBallMatrix();
    void ReleaseLevel();
    void CancelSwitch();
    void ResumeCamera();
    bool TransformBalls();
    BallSwitch m_Switch;
    CK_ID m_SwitchBall = 0;
    VxVector m_From, m_To, m_CameraPosition;

    IProperty *m_SwitchKey = nullptr;
    bool m_DualActive = false;
    bool m_BallNavActive = false;

    std::vector<CK3dObject *> m_Balls;
    std::vector<CK3dObject *> m_DualBalls;
    std::vector<std::string> m_TrafoTypes;
    CKDataArray *m_Energy = nullptr;
    CKDataArray *m_CurLevel = nullptr;
    CKDataArray *m_IngameParam = nullptr;

    struct PhysicsBall {
        std::string surface;
        float friction, elasticity, mass, linearDamp, rotDamp;
    };
    std::vector<PhysicsBall> m_PhysicsBalls;

    std::vector<CK3dObject *> m_DualResets;
    std::vector<CK3dObject *> m_DualFlames;
    int m_DualBallType = 0;
    CKGroup *m_DepthTestCubes = nullptr;

    CK3dEntity *m_CamTarget = nullptr;
    CK3dEntity *m_CamPos = nullptr;
    CKTargetCamera *m_InGameCam = nullptr;

    BML::Behavior::Session m_Behaviors;
    BML::Behavior::LiveNode m_SetNewBall;
    BML::Behavior::LiveNode m_DynamicPos;
    BML::Behavior::LiveNode m_PhysicsNewBall;
    BML::Behavior::LiveNode m_DeactivateBall;
    BML::Behavior::LiveSlot m_CurTrafo;
    BML::Behavior::LiveSlot m_NearestTrafo;
};
