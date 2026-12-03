#pragma once

#include <BML/Behavior.hpp>
#include <BML/Engine.hpp>
#include <BML/Mod.hpp>

#include <map>
#include <string>
#include <utility>
#include <vector>

class DebugUtilities final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;
    void OnProcess(const BML::Context &ctx) override;

    bool IsInLevel() const { return m_InLevel && !m_Paused; }

    void ChangeBallSpeed(const BML::Context &ctx, float times);
    void ResetBall(const BML::Context &ctx);
    bool KillBall(const BML::Context &ctx);

    int GetSectorCount(const BML::Context &ctx);
    void SetSector(const BML::Context &ctx, int index);

private:
    friend struct DebugUtilitiesTestAccess;

    void InitConfig(const BML::Context &ctx);
    bool EnsureSession(const BML::Context &ctx);

    BML::Behavior::Session m_Behaviors;
    BML::Behavior::Submission m_BallNavEdit;
    BML::Behavior::Edit::Port m_BallForcePort[2]{};
    BML::Input::BlockHandle m_ChangeBallBlock, m_SummonBlock;

    void OnEditScript_Gameplay_Ingame(const BML::Context &ctx, CKBehavior *script);
    void OnEditScript_Gameplay_Events(const BML::Context &ctx, CKBehavior *script);
    void UpdateBallForceKey(const BML::Context &ctx, int index, bool enabled);

    void OnProcess_Suicide(const BML::Context &ctx);
    void OnProcess_ChangeBall(const BML::Context &ctx);
    void OnProcess_ResetBall(const BML::Context &ctx);
    void OnProcess_ChangeSpeed(const BML::Context &ctx);
    void OnProcess_AddLife(const BML::Context &ctx);
    void OnProcess_SkipRender(const BML::Context &ctx);
    void OnProcess_Summon(const BML::Context &ctx);

    float m_DeltaTime = 0.0f;
    float m_SpeedTimes = 1.0f;

    bool m_InLevel = false;
    bool m_Paused = false;

    bool m_SkipRender = false;
    BML::Config::Key m_SkipRenderKey;

    BML::Config::Key m_BallCheat[2]{};

    BML::Config::Bool m_EnableSuicideKey;
    BML::Config::Key m_Suicide;
    bool m_SuicideCd = false;

    BML::Config::Key m_ChangeBall[3]{};
    int m_ChangeBallCd = 0;

    BML::Config::Bool m_SpeedNotification;
    BML::Config::Key m_SpeedupBall;
    bool m_Speedup = false;

    BML::Config::Key m_AddLife;
    bool m_AddLifeCd = false;

    BML::Engine::ObjectRef<CKDataArray> m_PhysicsBall;
    BML::Behavior::LiveSlot m_Force;
    std::map<std::string, float> m_Forces;

    BML::Config::Key m_ResetBall;
    BML::Behavior::LiveNode m_SetNewBall;

    BML::Behavior::LiveSlot m_CurTrafo;
    BML::Engine::ObjectRef<CKDataArray> m_CurLevel;
    BML::Engine::ObjectRef<CKDataArray> m_IngameParam;

    BML::Engine::ObjectRef<CK3dEntity> m_CamOrientRef;
    BML::Engine::ObjectRef<CK3dEntity> m_CamTarget;
    BML::Behavior::LiveSlot m_CurSector;
    BML::Behavior::LiveNode m_PhysicsNewBall;
    BML::Behavior::LiveNode m_DynamicPos;
    BML::Behavior::LiveNode m_DeactivateBall;

    BML::Config::Key m_AddBall[4]{};
    int m_CurSel = -1;
    BML::Engine::ObjectRef<CK3dEntity> m_CurObj;
    BML::Engine::ObjectRef<CK3dEntity> m_Balls[4]{};
    std::vector<std::pair<int, CK3dEntity *>> m_TempBalls;
    BML::Config::Key m_MoveKeys[6]{};
};
