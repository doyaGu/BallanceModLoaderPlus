#pragma once

#include <BML/Behavior.hpp>
#include <BML/Engine.hpp>
#include <BML/Mod.hpp>

#include <string>
#include <vector>

class DualBallControl final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;
    void OnProcess(const BML::Context &ctx) override;

private:
    friend struct DualBallControlTestAccess;

    void OnEditScript_Gameplay_Ingame(const BML::Context &ctx, CKBehavior *script);
    void HandlePostLoadLevel(const BML::Context &ctx);

    int GetCurrentSector(const BML::Context &ctx);
    int GetCurrentBallType(const BML::Context &ctx);
    bool ReleaseDualBall(const BML::Context &ctx);
    bool PhysicalizeDualBall(const BML::Context &ctx);
    bool ResetDualBallMatrix(const BML::Context &ctx);
    void ReleaseLevel();

    BML::Behavior::Session m_Behaviors;
    BML::Config::Key m_SwitchKey;
    bool m_DualActive = false;
    bool m_BallNavActive = false;
    float m_SwitchProgress = 0.0f;
    std::uint64_t m_LevelGeneration = 0;

    std::vector<CK3dObject *> m_Balls;
    std::vector<CK3dObject *> m_DualBalls;
    std::vector<std::string> m_TrafoTypes;
    BML::Engine::ObjectRef<CKDataArray> m_Energy;
    BML::Engine::ObjectRef<CKDataArray> m_CurLevel;
    BML::Engine::ObjectRef<CKDataArray> m_IngameParam;

    struct PhysicsBall {
        std::string surface;
        float friction, elasticity, mass, linearDamp, rotDamp;
    };
    std::vector<PhysicsBall> m_PhysicsBalls;

    std::vector<CK3dObject *> m_DualResets;
    std::vector<CK3dObject *> m_DualFlames;
    int m_DualBallType = 0;
    BML::Engine::ObjectRef<CKGroup> m_DepthTestCubes;

    BML::Engine::ObjectRef<CK3dEntity> m_CamTarget;
    BML::Engine::ObjectRef<CK3dEntity> m_CamMF;
    BML::Engine::ObjectRef<CK3dEntity> m_CamPos;
    BML::Engine::ObjectRef<CKTargetCamera> m_InGameCam;

    BML::Behavior::LiveNode m_SetNewBall;
    BML::Behavior::LiveNode m_DynamicPos;
    BML::Behavior::LiveNode m_PhysicsNewBall;
    BML::Behavior::LiveNode m_DeactivateBall;
    BML::Behavior::LiveSlot m_CurTrafo;
    BML::Behavior::LiveSlot m_NearestTrafo;
};
