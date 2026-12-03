#pragma once

#include <BML/Behavior.hpp>
#include <BML/Engine.hpp>
#include <BML/Guids.h>
#include <BML/Mod.hpp>

class BallSticky final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;
    void OnProcess(const BML::Context &ctx) override;

private:
    void OnEditScript_Gameplay_Ingame(const BML::Context &ctx, CKBehavior *script);

    BML::Behavior::Session m_Behaviors;
    BML::Behavior::Submission m_BallNavEdit;
    BML::Behavior::Edit::Port m_StickyForcePort[2]{};
    BML::Engine::ObjectRef<CK3dEntity> m_BallRef[2]{};
    BML::Engine::ObjectRef<CKDataArray> m_CurLevel;
    float m_StickyImpulse = 0;
    bool m_HasLastSticky = false;
    bool m_LastSticky = false;
};
