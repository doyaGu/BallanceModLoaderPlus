#include "CameraUtilities.h"

#include <algorithm>
#include <string_view>

namespace {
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

BML_DEFINE_MOD(CameraUtilities, {
    .Id = "CameraUtilities",
    .Name = "Camera Utilities",
    .Version = BML_VERSION,
    .Author = "Gamepiaynmo & Kakuty",
    .Description = "Camera utilities for Ballance.",
    .MinimumLoaderVersion = BML_VERSION,
})

void CameraUtilities::OnLoad(const BML::Context &ctx) {
    auto cfg = ctx.Config();
    (void)cfg.SetCategoryComment("Camera", "Camera Utilities");

    m_CamOn = cfg.Bool("Camera", "Enable", false, "Enable Camera Utilities [Cheat Mode Only]");
    m_CamReset = cfg.Key("Camera", "Reset", BML::Key::D, "Reset Camera");
    m_Cam45 = cfg.Key("Camera", "Rotate45", BML::Key::W, "Set to 45 degrees");
    m_CamRot[0] = cfg.Key("Camera", "RotateLeft", BML::Key::Q, "Rotate the camera");
    m_CamRot[1] = cfg.Key("Camera", "RotateRight", BML::Key::E, "Rotate the camera");
    m_CamY[0] = cfg.Key("Camera", "MoveUp", BML::Key::A, "Move the camera");
    m_CamY[1] = cfg.Key("Camera", "MoveDown", BML::Key::Z, "Move the camera");
    m_CamZ[0] = cfg.Key("Camera", "MoveFront", BML::Key::S, "Move the camera");
    m_CamZ[1] = cfg.Key("Camera", "MoveBack", BML::Key::X, "Move the camera");

    (void)ctx.Events().OnLoadObject(
        [this](const BML::Context &c, const BML::Mod::LoadObjectEvent &event) {
            if (!ResourceIs(event.Filename, "3D Entities\\Camera.nmo"))
                return;
            m_CamPos = BML::Engine::FindRef<CK3dEntity>(c, "Cam_Pos").ValueOr({});
            m_CamOrient = BML::Engine::FindRef<CK3dEntity>(c, "Cam_Orient").ValueOr({});
            m_CamOrientRef = BML::Engine::FindRef<CK3dEntity>(c, "Cam_OrientRef").ValueOr({});
            m_CamTarget = BML::Engine::FindRef<CK3dEntity>(c, "Cam_Target").ValueOr({});
        });
}

void CameraUtilities::OnProcess(const BML::Context &ctx) {
    auto engine = BML::Engine::BorrowContext(ctx);
    if (!engine)
        return;
    m_DeltaTime = engine.Value()->GetTimeManager()->GetLastDeltaTime() / 10;

    if (!(m_CamOn.Get() && ctx.Gameplay().IsPlaying()))
        return;

    auto *camPos = BML::Engine::Borrow(ctx, m_CamPos).ValueOr(nullptr);
    auto *camOrient = BML::Engine::Borrow(ctx, m_CamOrient).ValueOr(nullptr);
    auto *camOrientRef = BML::Engine::Borrow(ctx, m_CamOrientRef).ValueOr(nullptr);
    auto *camTarget = BML::Engine::Borrow(ctx, m_CamTarget).ValueOr(nullptr);
    if (!camPos || !camOrient || !camOrientRef || !camTarget)
        return;

    auto input = ctx.Input();
    VxVector vect;
    VxQuaternion quat;

    if (input.IsKeyPressed(m_Cam45.Get())) {
        vect = VxVector(0, 1, 0);
        camOrientRef->Rotate(&vect, PI / 4, camOrientRef);
        camOrient->SetQuaternion(&quat, camOrientRef);
    }
    if (input.IsKeyDown(m_CamRot[0].Get())) {
        vect = VxVector(0, 1, 0);
        camOrientRef->Rotate(&vect, -0.01f * m_DeltaTime, camOrientRef);
        camOrient->SetQuaternion(&quat, camOrientRef);
    }
    if (input.IsKeyDown(m_CamRot[1].Get())) {
        vect = VxVector(0, 1, 0);
        camOrientRef->Rotate(&vect, 0.01f * m_DeltaTime, camOrientRef);
        camOrient->SetQuaternion(&quat, camOrientRef);
    }
    if (input.IsKeyDown(m_CamY[0].Get())) {
        vect = VxVector(0, 0.15f * m_DeltaTime, 0);
        camPos->Translate(&vect, camOrientRef);
    }
    if (input.IsKeyDown(m_CamY[1].Get())) {
        vect = VxVector(0, -0.15f * m_DeltaTime, 0);
        camPos->Translate(&vect, camOrientRef);
    }
    if (input.IsKeyDown(m_CamZ[0].Get())) {
        VxVector position;
        camPos->GetPosition(&position, camOrientRef);
        position.z = (std::min)(position.z + 0.1f * m_DeltaTime, -0.1f);
        camPos->SetPosition(&position, camOrientRef);
    }
    if (input.IsKeyDown(m_CamZ[1].Get())) {
        vect = VxVector(0, 0, -0.1f * m_DeltaTime);
        camPos->Translate(&vect, camOrientRef);
    }
    if (input.IsKeyDown(m_CamReset.Get())) {
        VxQuaternion rotation;
        camOrientRef->GetQuaternion(&rotation, camTarget);
        if (rotation.angle > 0.9f)
            rotation = VxQuaternion();
        else {
            rotation = rotation + VxQuaternion();
            rotation *= 0.5f;
        }
        camOrientRef->SetQuaternion(&rotation, camTarget);
        camOrient->SetQuaternion(&quat, camOrientRef);
        vect = VxVector(0, 35, -22);
        camPos->SetPosition(&vect, camOrient);
    }
}
