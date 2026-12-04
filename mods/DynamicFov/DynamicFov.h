#pragma once

#include <BML/Behavior.hpp>
#include <BML/Engine.hpp>
#include <BML/Mod.hpp>

class DynamicFov final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;

    void OnProcess(const BML::Context &ctx) override;

private:
    void RestoreFov(const BML::Context &ctx);

    void SetInactive(const BML::Context &ctx) {
        if (auto res = ctx.Timers().AfterTicks(1, [this]() { m_IsActive = false; }); !res) {
            m_IsActive = false;
            ctx.Log().Warn(std::string("Failed to schedule DynamicFov deactivate timer: ") +
                           std::string(res.Error().Text()));
        }
    }

    BML::Behavior::Session m_Behaviors;
    BML::Behavior::Submission m_BallMgrTap;
    BML::Behavior::LiveNode m_IngameNode;
    BML::Behavior::LiveNode m_DynamicPosNode;
    BML::Engine::ObjectRef<CKTargetCamera> m_InGameCam;
    BML::Engine::ObjectRef<CKDataArray> m_CurLevel;

    float m_BaselineFov = 0.0f;
    bool m_AdjustedFov = false;
    bool m_IsActive = false;
    bool m_WasPaused = false;
    VxVector m_LastPos{};

    BML::Config::Bool m_Enabled;
};
