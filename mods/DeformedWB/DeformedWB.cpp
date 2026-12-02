#include "DeformedWB.h"

#include <algorithm>
#include <random>
#include <string_view>

namespace {
std::default_random_engine g_RandomEngine;

bool ResourceIs(std::string_view path, std::string_view expected) {
    if (path.size() != expected.size())
        return false;
    for (size_t i = 0; i < path.size(); ++i) {
        char a = path[i] == '\\' ? '/' : path[i];
        char b = expected[i] == '\\' ? '/' : expected[i];
        if (a >= 'A' && a <= 'Z')
            a += 32;
        if (b >= 'A' && b <= 'Z')
            b += 32;
        if (a != b)
            return false;
    }
    return true;
}
} // namespace

BML_DEFINE_MOD(DeformedWB, {
    .Id = "DeformedWB",
    .Name = "Deformed Wooden Ball",
    .Version = BML_VERSION,
    .Author = "Gamepiaynmo",
    .Description = "Randomly deform the player wooden ball. This does not affect the physical volume.",
    .MinimumLoaderVersion = BML_VERSION,
})

void DeformedWB::OnLoad(const BML::Context &ctx) {
    m_Enabled = ctx.Config().Bool("Misc", "Enable", false, "Enable deforming player wooden ball");
    m_Extent = ctx.Config().Float(
        "Misc", "Extent", 0.25f,
        "A float ranged from 0 to 1 representing the extent of deformation");

    (void)ctx.Events().OnLoadObject(
        [this](const BML::Context &c, const BML::Mod::LoadObjectEvent &event) {
            HandleLoadObject(c, event);
        });
    (void)ctx.Events().OnStartLevel([this](const BML::Context &c) { HandleStartLevel(c); });
}

void DeformedWB::HandleLoadObject(const BML::Context &ctx,
                                  const BML::Mod::LoadObjectEvent &event) {
    if (!ResourceIs(event.Filename, "3D Entities\\Balls.nmo"))
        return;

    m_BallMesh = BML::Engine::FindRef<CKMesh>(ctx, "Ball_Wood_Mesh").ValueOr({});
    auto *ballMesh = BML::Engine::Borrow(ctx, m_BallMesh).ValueOr(nullptr);
    if (!ballMesh)
        return;

    m_Vertices.resize(ballMesh->GetVertexCount());
    m_Normals.resize(ballMesh->GetVertexCount());
    for (int i = 0; i < ballMesh->GetVertexCount(); i++) {
        ballMesh->GetVertexPosition(i, &m_Vertices[i]);
        ballMesh->GetVertexNormal(i, &m_Normals[i]);
    }
}

void DeformedWB::HandleStartLevel(const BML::Context &ctx) {
    auto *ballMesh = BML::Engine::Borrow(ctx, m_BallMesh).ValueOr(nullptr);
    if (!ballMesh || m_Vertices.empty())
        return;

    if (m_Enabled.Get()) {
        std::uniform_real_distribution<float> rnd(-1, 1);
        VxMatrix proj, invp, scale, invs;
        proj.SetIdentity();
        scale.SetIdentity();
        invs.SetIdentity();
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++)
                proj[i][j] = rnd(g_RandomEngine);
            for (int j = 0; j < i; j++)
                proj[i] -= DotProduct(proj[i], proj[j]) * proj[j];
            proj[i] = Normalize(proj[i]);
            scale[i][i] = rnd(g_RandomEngine) * m_Extent.Get() + 1;
        }

        float slen = scale[0][0] + scale[1][1] + scale[2][2];
        for (int i = 0; i < 3; i++) {
            scale[i][i] *= 3 / slen;
            invs[i][i] = 1 / scale[i][i];
        }

        Vx3DTransposeMatrix(invp, proj);
        VxMatrix def = proj * scale * invp, invd = proj * invs * invp;
        for (int i = 0; i < ballMesh->GetVertexCount(); i++) {
            VxVector vertex = def * m_Vertices[i];
            VxVector normal = invd * m_Normals[i];
            ballMesh->SetVertexPosition(i, &vertex);
            ballMesh->SetVertexNormal(i, &normal);
        }
    } else {
        VxVector tmp;
        ballMesh->GetVertexPosition(0, &tmp);
        if (tmp != m_Vertices[0]) {
            for (int i = 0; i < ballMesh->GetVertexCount(); i++) {
                ballMesh->SetVertexPosition(i, &m_Vertices[i]);
                ballMesh->SetVertexNormal(i, &m_Normals[i]);
            }
        }
    }
}
