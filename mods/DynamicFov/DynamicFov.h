#pragma once

#include <BML/Behavior.hpp>
#include <BML/Engine.hpp>
#include <BML/Mod.hpp>

#include <vector>

class DynamicFov final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;

    void OnProcess(const BML::Context &ctx) override;

private:
    void SetInactive(const BML::Context &ctx) {
        if (auto res = ctx.Timers().AfterTicks(1, [this]() { m_IsActive = false; }); !res) {
            m_IsActive = false;
            ctx.Log().Warn(std::string("Failed to schedule DynamicFov deactivate timer: ") +
                           std::string(res.Error().Text()));
        }
    }

    std::vector<BML::Behavior::Instance> m_Hooks;
    BML::Behavior::Session m_Behaviors;
    BML::Engine::ObjectRef<CKTargetCamera> m_InGameCam;
    BML::Engine::ObjectRef<CKDataArray> m_CurLevel;
    BML::Engine::ObjectRef<CKBehavior> m_IngameScript;
    BML::Engine::ObjectRef<CKBehavior> m_DynamicPos;

    bool m_IsActive = false;
    bool m_WasPaused = false;
    VxVector m_LastPos{};

    BML::Config::Bool m_Enabled;
};
