#pragma once

#include <BML/Engine.hpp>
#include <BML/Mod.hpp>

class TravelMode final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;
    void OnUnload(const BML::Context &ctx) override;
    void OnProcess(const BML::Context &ctx) override;

    void EnterTravelCam(const BML::Context &ctx);
    void ExitTravelCam(const BML::Context &ctx);
    bool IsInTravelCam(const BML::Context &ctx) const;

private:
    float m_DeltaTime = 0.0f;

    float m_TravelSpeed = 0.2f;
    float m_RotateSpeed = 0.2f;
    BML::Engine::ObjectRef<CKCamera> m_TravelCam;
};
