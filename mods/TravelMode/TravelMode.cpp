#include "TravelMode.h"
#include "TravelCommand.h"

#include <BML/TypeConvert.h>

BML_DEFINE_MOD(TravelMode, {
    .Id = "TravelMode",
    .Name = "Travel Mode",
    .Version = BML_VERSION,
    .Author = "Gamepiaynmo & Kakuty",
    .Description = "Travel Mode for Ballance.",
    .MinimumLoaderVersion = BML_VERSION,
})

void TravelMode::OnLoad(const BML::Context &ctx) {
    TravelCommand::Register(ctx, *this);

    (void)ctx.Events().OnExitGame([this](const BML::Context &c) { ExitTravelCam(c); });
    (void)ctx.Events().OnPreExitLevel([this](const BML::Context &c) { ExitTravelCam(c); });
}

void TravelMode::OnUnload(const BML::Context &ctx) { ExitTravelCam(ctx); }

void TravelMode::OnProcess(const BML::Context &ctx) {
    auto engine = BML::Engine::BorrowContext(ctx);
    auto rcResult = BML::Engine::BorrowRenderContext(ctx);
    if (!engine || !rcResult)
        return;

    m_DeltaTime = engine.Value()->GetTimeManager()->GetLastDeltaTime() / 10;

    CKCamera *travelCam = BML::Engine::Borrow(ctx, m_TravelCam).ValueOr(nullptr);
    CKRenderContext *rc = rcResult.Value();
    if (ctx.Gameplay().IsPaused() || !travelCam || rc->GetAttachedCamera() != travelCam)
        return;

    auto input = ctx.Input();
    if (input.IsKeyDown(BML::Key::Num1)) {
        m_TravelSpeed = 0.2f;
    } else if (input.IsKeyDown(BML::Key::Num2)) {
        m_TravelSpeed = 0.4f;
    } else if (input.IsKeyDown(BML::Key::Num3)) {
        m_TravelSpeed = 0.8f;
    } else if (input.IsKeyDown(BML::Key::Num4)) {
        m_TravelSpeed = 1.6f;
    } else if (input.IsKeyDown(BML::Key::Num5)) {
        m_TravelSpeed = 2.4f;
    }

    if (input.IsKeyDown(BML::Key::LControl)) {
        if (input.IsKeyDown(BML::Key::Num1)) {
            m_RotateSpeed = 0.2f;
        } else if (input.IsKeyDown(BML::Key::Num2)) {
            m_RotateSpeed = 0.4f;
        } else if (input.IsKeyDown(BML::Key::Num3)) {
            m_RotateSpeed = 0.6f;
        } else if (input.IsKeyDown(BML::Key::Num4)) {
            m_RotateSpeed = 0.8f;
        } else if (input.IsKeyDown(BML::Key::Num5)) {
            m_RotateSpeed = 1.0f;
        }
    }

    VxVector vect;
    if (input.IsKeyDown(BML::Key::W)) {
        vect = VxVector(0, 0, m_TravelSpeed * m_DeltaTime);
        travelCam->Translate(&vect, travelCam);
    }
    if (input.IsKeyDown(BML::Key::S)) {
        vect = VxVector(0, 0, -m_TravelSpeed * m_DeltaTime);
        travelCam->Translate(&vect, travelCam);
    }
    if (input.IsKeyDown(BML::Key::A)) {
        vect = VxVector(-m_TravelSpeed * m_DeltaTime, 0, 0);
        travelCam->Translate(&vect, travelCam);
    }
    if (input.IsKeyDown(BML::Key::D)) {
        vect = VxVector(m_TravelSpeed * m_DeltaTime, 0, 0);
        travelCam->Translate(&vect, travelCam);
    }
    if (input.IsKeyDown(BML::Key::Space)) {
        vect = VxVector(0, m_TravelSpeed * m_DeltaTime, 0);
        travelCam->Translate(&vect);
    }
    if (input.IsKeyDown(BML::Key::LShift)) {
        vect = VxVector(0, -m_TravelSpeed * m_DeltaTime, 0);
        travelCam->Translate(&vect);
    }

    auto mouse = input.Mouse();
    if (!mouse)
        return;
    VxVector delta = BML::Convert::ToVxVector(mouse.Value().RelativePosition);
    const float factor = (180.0f / PI) * m_RotateSpeed * m_DeltaTime;
    const int width = rc->GetWidth();
    const int height = rc->GetHeight();
    if (delta.x != 0 && width > 0) {
        vect = VxVector(0, 1, 0);
        travelCam->Rotate(&vect, (-delta.x / static_cast<float>(width)) * factor);
    }
    if (delta.y != 0 && height > 0) {
        vect = VxVector(1, 0, 0);
        travelCam->Rotate(&vect, (-delta.y / static_cast<float>(height)) * factor, travelCam);
    }
}

void TravelMode::EnterTravelCam(const BML::Context &ctx) {
    if (IsInTravelCam(ctx))
        return;

    CKCamera *cam = BML::Engine::TryFind<CKTargetCamera>(ctx, "InGameCam");
    auto engine = BML::Engine::BorrowContext(ctx);
    auto rc = BML::Engine::BorrowRenderContext(ctx);
    if (!cam || !engine || !rc)
        return;

    auto *travelCam = static_cast<CKCamera *>(engine.Value()->CreateObject(CKCID_CAMERA, "TravelCam"));
    travelCam->SetWorldMatrix(cam->GetWorldMatrix());
    int width = 0, height = 0;
    cam->GetAspectRatio(width, height);
    travelCam->SetAspectRatio(width, height);
    travelCam->SetFov(cam->GetFov());
    rc.Value()->AttachViewpointToCamera(travelCam);
    m_TravelCam = BML::Engine::ObjectRef<CKCamera>(
        BML::Engine::ReferenceObject(ctx, travelCam).Value());

    (void)ctx.Commands().Execute("hud off");
}

void TravelMode::ExitTravelCam(const BML::Context &ctx) {
    CKCamera *travelCam = BML::Engine::Borrow(ctx, m_TravelCam).ValueOr(nullptr);
    if (!travelCam) {
        m_TravelCam = {};
        return;
    }

    CKCamera *cam = BML::Engine::TryFind<CKTargetCamera>(ctx, "InGameCam");
    if (auto rc = BML::Engine::BorrowRenderContext(ctx); rc && cam)
        rc.Value()->AttachViewpointToCamera(cam);
    if (auto engine = BML::Engine::BorrowContext(ctx))
        engine.Value()->DestroyObject(travelCam);
    m_TravelCam = {};

    (void)ctx.Commands().Execute("hud on");
}

bool TravelMode::IsInTravelCam(const BML::Context &ctx) const {
    CKCamera *travelCam = BML::Engine::Borrow(ctx, m_TravelCam).ValueOr(nullptr);
    auto rc = BML::Engine::BorrowRenderContext(ctx);
    return travelCam && rc && rc.Value()->GetAttachedCamera() == travelCam;
}
