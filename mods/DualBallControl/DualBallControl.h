#pragma once

#include <vector>

#include <BML/BMLAll.h>
#include <BML/Behavior.hpp>
#include "BallSwitch.h"
#include "../Common/CheckedObject.h"
#include <memory>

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
    void OnPostStartMenu() override;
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
    CheckedObject<CK3dObject> m_SwitchBall;
    std::shared_ptr<int> m_Lifetime = std::make_shared<int>(0);

    template <class T>
    T *Resolve(const CheckedObject<T> &object) const {
        return object.Get(m_Behaviors, m_BML->GetCKContext());
    }
    VxVector m_From, m_To, m_CameraPosition;

    IProperty *m_SwitchKey = nullptr;
    bool m_DualActive = false;
    bool m_BallNavActive = false;

    std::vector<CheckedObject<CK3dObject>> m_Balls;
    std::vector<CheckedObject<CK3dObject>> m_DualBalls;
    std::vector<std::string> m_TrafoTypes;
    CheckedObject<CKDataArray> m_Energy;
    CheckedObject<CKDataArray> m_CurLevel;
    CheckedObject<CKDataArray> m_IngameParam;

    struct PhysicsBall {
        std::string surface;
        float friction, elasticity, mass, linearDamp, rotDamp;
    };
    std::vector<PhysicsBall> m_PhysicsBalls;

    std::vector<CheckedObject<CK3dObject>> m_DualResets;
    std::vector<CheckedObject<CK3dObject>> m_DualFlames;
    int m_DualBallType = 0;
    CheckedObject<CKGroup> m_DepthTestCubes;

    CheckedObject<CK3dEntity> m_CamTarget;
    CheckedObject<CK3dEntity> m_CamPos;
    CheckedObject<CKTargetCamera> m_InGameCam;

    BML::Behavior::Session m_Behaviors;
    BML::Behavior::LiveNode m_SetNewBall;
    BML::Behavior::LiveNode m_DynamicPos;
    BML::Behavior::LiveNode m_PhysicsNewBall;
    BML::Behavior::LiveNode m_DeactivateBall;
    BML::Behavior::LiveSlot m_CurTrafo;
    BML::Behavior::LiveSlot m_NearestTrafo;
};
