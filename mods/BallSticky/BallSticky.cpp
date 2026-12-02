#include "BallSticky.h"

#include <cstring>

using namespace ScriptHelper;

BML_DEFINE_MOD(BallSticky, {
    .Id = "BallSticky",
    .Name = "Ball Sticky",
    .Version = BML_VERSION,
    .Author = "Gamepiaynmo",
    .Description = "Add a new ball type that can climb walls.",
    .MinimumLoaderVersion = BML_VERSION,
})

void BallSticky::OnLoad(const BML::Context &ctx) {
    m_StickyImpulse = 90.0f;
    auto gameplay = ctx.Gameplay();
    gameplay.RegisterBallType({"Ball_Sticky.nmo", "sticky", "Sticky", "Ball_Sticky", 10.0f, 0.0f,
                               1.4f, "Ball", 1.0f, 7.0f, 0.15f, 2.0f})
        .Value();
    gameplay.RegisterModuleBall({"P_Ball_Sticky", false, 10.0f, 0.0f, 1.4f, "", false, true,
                                 false, 0.8f, 7.0f, 2.0f})
        .Value();
    gameplay.RegisterTrafo({"P_Trafo_Sticky"}).Value();

    auto *engine = BML::Engine::BorrowContext(ctx).Value();
    for (int i = 0; i < 2; i++) {
        auto *entity = static_cast<CK3dEntity *>(engine->CreateObject(CKCID_3DENTITY, "Ball_Sticky_Ref"));
        engine->GetCurrentScene()->AddObjectToScene(entity);
        m_BallRef[i] = BML::Engine::ObjectRef<CK3dEntity>(
            BML::Engine::ReferenceObject(ctx, entity).Value());
    }

    (void)ctx.Events().OnLoadScript(
        [this](const BML::Context &c, const BML::Mod::LoadScriptEvent &event) {
            auto borrowed = BML::Engine::BorrowObject<CKBehavior>(c, event.Script);
            if (!borrowed)
                return;
            auto *script = borrowed.Value();
            if (script->GetName() && !std::strcmp(script->GetName(), "Gameplay_Ingame"))
                OnEditScript_Gameplay_Ingame(c, script);
        });
}

void BallSticky::OnProcess(const BML::Context &ctx) {
    auto *curLevel = BML::Engine::Borrow(ctx, m_CurLevel).ValueOr(nullptr);
    if (!ctx.Gameplay().IsIngame() || !curLevel)
        return;

    auto *ballRef0 = BML::Engine::Borrow(ctx, m_BallRef[0]).ValueOr(nullptr);
    auto *ballRef1 = BML::Engine::Borrow(ctx, m_BallRef[1]).ValueOr(nullptr);
    auto *force0 = BML::Engine::Borrow(ctx, m_StickyForce[0]).ValueOr(nullptr);
    auto *force1 = BML::Engine::Borrow(ctx, m_StickyForce[1]).ValueOr(nullptr);
    auto *curBall = static_cast<CK3dEntity *>(curLevel->GetElementObject(0, 1));
    if (curBall && ballRef0 && ballRef1 && force0 && force1) {
        VxVector pos;
        curBall->GetPosition(&pos);
        pos.y += 1;
        ballRef0->SetPosition(&pos);
        pos.y -= 2;
        ballRef1->SetPosition(&pos);

        bool isSticky = curBall->GetName() && !std::strcmp(curBall->GetName(), "Ball_Sticky");
        SetParamValue(force0, isSticky ? m_StickyImpulse : 0);
        SetParamValue(force1, isSticky ? -m_StickyImpulse : 0);
    }
}

void BallSticky::OnEditScript_Gameplay_Ingame(const BML::Context &ctx, CKBehavior *script) {
    m_CurLevel = BML::Engine::FindRef<CKDataArray>(ctx, "CurrentLevel").ValueOr({});

    CKBehavior *ballNav = FindFirstBB(script, "Ball Navigation");
    CKBehavior *oForce = FindFirstBB(ballNav, "SetPhysicsForce");
    CKBehavior *forces[8], *keepActive[8], *perSecond[8];
    auto *force0 = CreateParamValue(ballNav, "Force", CKPGUID_FLOAT, m_StickyImpulse);
    auto *force1 = CreateParamValue(ballNav, "Force", CKPGUID_FLOAT, -m_StickyImpulse);
    m_StickyForce[0] =
        BML::Engine::ObjectRef<CKParameter>(BML::Engine::ReferenceObject(ctx, force0).Value());
    m_StickyForce[1] =
        BML::Engine::ObjectRef<CKParameter>(BML::Engine::ReferenceObject(ctx, force1).Value());
    CKParameter *forceParams[2] = {force0, force1};
    auto *ballRef0 = BML::Engine::Borrow(ctx, m_BallRef[0]).ValueOr(nullptr);
    auto *ballRef1 = BML::Engine::Borrow(ctx, m_BallRef[1]).ValueOr(nullptr);
    CKParameter *posRef[2] = {CreateParamObject(ballNav, "PosRef", CKPGUID_3DENTITY, ballRef0),
                              CreateParamObject(ballNav, "PosRef", CKPGUID_3DENTITY, ballRef1)};
    for (int i = 0; i < 8; i++) {
        keepActive[i] = CreateBB(ballNav, VT_LOGICS_KEEPACTIVE);
        perSecond[i] = CreateBB(ballNav, VT_LOGICS_PERSECOND);
        perSecond[i]->GetInputParameter(0)->SetDirectSource(forceParams[i % 2]);
        CreateLink(ballNav, keepActive[i], perSecond[i], 1);
        forces[i] = CreateBB(ballNav, PHYSICS_RT_PHYSICSIMPULSE, true);
        forces[i]->GetTargetParameter()->ShareSourceWith(oForce->GetTargetParameter());
        forces[i]->GetInputParameter(0)->ShareSourceWith(oForce->GetInputParameter(0));
        forces[i]->GetInputParameter(1)->SetDirectSource(posRef[i % 2]);
        forces[i]->GetInputParameter(3)->ShareSourceWith(oForce->GetInputParameter(3));
        forces[i]->GetInputParameter(4)->SetDirectSource(perSecond[i]->GetOutputParameter(0));
        CreateLink(ballNav, perSecond[i], forces[i]);
    }

    int cnt = 0;
    FindBB(
        ballNav,
        [ballNav, &forces, &keepActive, &cnt](CKBehavior *beh) {
            VxVector dir;
            beh->GetInputParameterValue(2, &dir);
            int idx = -1;
            if (dir.x == 1)
                idx = 0;
            if (dir.x == -1)
                idx = 2;
            if (dir.z == 1)
                idx = 4;
            if (dir.z == -1)
                idx = 6;
            if (idx >= 0) {
                cnt++;
                for (int i = idx; i < idx + 2; i++) {
                    forces[i]->GetInputParameter(2)->ShareSourceWith(beh->GetInputParameter(2));
                    CreateLink(ballNav, beh, keepActive[i], 0, 1);
                    CreateLink(ballNav, beh, keepActive[i], 1, 0);
                }
            }
            return cnt < 4;
        },
        "SetPhysicsForce");
}
