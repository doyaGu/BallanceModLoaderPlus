#pragma once

#include <BML/Engine.hpp>
#include <BML/Mod.hpp>

class CameraUtilities final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;
    void OnProcess(const BML::Context &ctx) override;

private:
    float m_DeltaTime = 0.0f;

    BML::Config::Key m_CamRot[2]{};
    BML::Config::Key m_CamY[2]{};
    BML::Config::Key m_CamZ[2]{};
    BML::Config::Key m_Cam45;
    BML::Config::Key m_CamReset;
    BML::Config::Bool m_CamOn;

    BML::Engine::ObjectRef<CK3dEntity> m_CamPos;
    BML::Engine::ObjectRef<CK3dEntity> m_CamOrient;
    BML::Engine::ObjectRef<CK3dEntity> m_CamOrientRef;
    BML::Engine::ObjectRef<CK3dEntity> m_CamTarget;
};
