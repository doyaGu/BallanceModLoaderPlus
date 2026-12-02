#pragma once

#include <BML/Engine.hpp>
#include <BML/Mod.hpp>

#include <vector>

class DeformedWB final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;

private:
    void HandleLoadObject(const BML::Context &ctx, const BML::Mod::LoadObjectEvent &event);
    void HandleStartLevel(const BML::Context &ctx);

    BML::Engine::ObjectRef<CKMesh> m_BallMesh;
    std::vector<VxVector> m_Vertices;
    std::vector<VxVector> m_Normals;
    BML::Config::Bool m_Enabled;
    BML::Config::Float m_Extent;
};
