#include "BallSticky.h"

#include <algorithm>
#include <cstring>
#include <iterator>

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
    gameplay.RegisterModulBall({"P_Ball_Sticky", false, 10.0f, 0.0f, 1.4f, "", false, true,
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
    if (!ctx.Gameplay().IsIngame() || !curLevel || !m_BallNavEdit)
        return;

    auto *ballRef0 = BML::Engine::Borrow(ctx, m_BallRef[0]).ValueOr(nullptr);
    auto *ballRef1 = BML::Engine::Borrow(ctx, m_BallRef[1]).ValueOr(nullptr);
    auto *curBall = static_cast<CK3dEntity *>(curLevel->GetElementObject(0, 1));
    if (curBall && ballRef0 && ballRef1) {
        VxVector pos;
        curBall->GetPosition(&pos);
        pos.y += 1;
        ballRef0->SetPosition(&pos);
        pos.y -= 2;
        ballRef1->SetPosition(&pos);

        const bool isSticky = curBall->GetName() && !std::strcmp(curBall->GetName(), "Ball_Sticky");
        if (!m_HasLastSticky || m_LastSticky != isSticky) {
            const float force = isSticky ? m_StickyImpulse : 0.0f;
            if (!m_BallNavEdit.SetInput(m_StickyForcePort[0], force))
                return;
            if (!m_BallNavEdit.SetInput(m_StickyForcePort[1], -force)) {
                const float previous = !m_HasLastSticky || m_LastSticky ? m_StickyImpulse : 0.0f;
                if (!m_BallNavEdit.SetInput(m_StickyForcePort[0], previous))
                    ctx.Log().Warn("Could not restore the previous BallSticky force.");
                return;
            }
            m_HasLastSticky = true;
            m_LastSticky = isSticky;
        }
    }
}

void BallSticky::OnEditScript_Gameplay_Ingame(const BML::Context &ctx, CKBehavior *script) {
    m_CurLevel = BML::Engine::FindRef<CKDataArray>(ctx, "CurrentLevel").ValueOr({});
    m_BallNavEdit = {};
    m_StickyForcePort[0] = {};
    m_StickyForcePort[1] = {};
    m_HasLastSticky = false;
    m_LastSticky = false;

    if (!script)
        return;
    if (!m_Behaviors) {
        auto opened = BML::Behavior::Session::Open(ctx);
        if (!opened) {
            ctx.Log().Warn("Failed to open Behavior session for BallSticky: " +
                           opened.GetStatus().Message);
            return;
        }
        m_Behaviors = std::move(opened).Value();
    }

    auto ingameGraph = m_Behaviors.Inspect(script);
    if (!ingameGraph) {
        ctx.Log().Warn("Failed to inspect Gameplay_Ingame for BallSticky: " +
                       ingameGraph.GetStatus().Message);
        return;
    }
    const auto ballNavNodes = ingameGraph->FindAll("Ball Navigation");
    if (ballNavNodes.size() != 1)
        return;
    auto ballNavGraph = ingameGraph->Inspect(ballNavNodes.front());
    if (!ballNavGraph) {
        ctx.Log().Warn("Failed to inspect Ball Navigation for BallSticky: " +
                       ballNavGraph.GetStatus().Message);
        return;
    }
    const auto forceNodes = ballNavGraph->FindAll("SetPhysicsForce");
    BML::Behavior::Node matchedNodes[4];
    for (const auto &node : forceNodes) {
        const auto observed = ballNavGraph->Read(node.Pin(2));
        if (!observed) {
            ctx.Log().Warn("Could not read a BallSticky force direction.");
            return;
        }
        const auto dir = observed->As<VxVector>();
        if (!dir) {
            ctx.Log().Warn("Could not read a BallSticky force direction.");
            return;
        }

        const VxVector &value = dir.Value();
        int slot = -1;
        if (value.y == 0.0f && value.z == 0.0f)
            slot = value.x == 1.0f ? 0 : value.x == -1.0f ? 1 : -1;
        if (value.y == 0.0f && value.x == 0.0f)
            slot = value.z == 1.0f ? 2 : value.z == -1.0f ? 3 : -1;
        if (slot < 0)
            continue;
        if (matchedNodes[slot]) {
            ctx.Log().Warn("BallSticky found multiple forces in the same direction.");
            return;
        }
        matchedNodes[slot] = node;
    }
    if (std::any_of(std::begin(matchedNodes), std::end(matchedNodes),
                    [](const auto &node) { return !node; })) {
        ctx.Log().Warn("BallSticky needs a force for each horizontal direction.");
        return;
    }

    BML::Behavior::Edit edit;
    auto root = edit.Root();
    auto oForce = root.Use(forceNodes.front());

    BML::Behavior::Edit::Port forcePorts[2] = {
        root.AppendLocal("Force", CKPGUID_FLOAT),
        root.AppendLocal("Force", CKPGUID_FLOAT),
    };
    root.Bind(forcePorts[0], m_StickyImpulse);
    root.Bind(forcePorts[1], -m_StickyImpulse);

    BML::Behavior::Edit::Port posRefPorts[2] = {
        root.AppendLocal("PosRef", CKPGUID_3DENTITY),
        root.AppendLocal("PosRef", CKPGUID_3DENTITY),
    };
    root.Bind(posRefPorts[0],
              BML::Behavior::Value::Object(CKPGUID_3DENTITY, m_BallRef[0].Raw()));
    root.Bind(posRefPorts[1],
              BML::Behavior::Value::Object(CKPGUID_3DENTITY, m_BallRef[1].Raw()));

    const auto keepActiveBlock = m_Behaviors.Use(VT_LOGICS_KEEPACTIVE);
    const auto perSecondBlock = m_Behaviors.Use(VT_LOGICS_PERSECOND);
    const auto impulseBlock = m_Behaviors.Use(PHYSICS_RT_PHYSICSIMPULSE);

    BML::Behavior::Edit::Node forces[8];
    BML::Behavior::Edit::Node keepActive[8];
    BML::Behavior::Edit::Node perSecond[8];
    for (int i = 0; i < 8; ++i) {
        keepActive[i] = root.Add(keepActiveBlock);
        perSecond[i] = root.Add(perSecondBlock);
        root.Bind(perSecond[i].Pin(0), forcePorts[i % 2]);
        root.Flow(keepActive[i].Out(1), perSecond[i].In(0));

        forces[i] = root.Add(impulseBlock);
        root.Share(forces[i].Target(), oForce.Target());
        root.Share(forces[i].Pin(0), oForce.Pin(0));
        root.Bind(forces[i].Pin(1), posRefPorts[i % 2]);
        root.Share(forces[i].Pin(3), oForce.Pin(3));
        root.Bind(forces[i].Pin(4), perSecond[i].Pout(0));
        root.Flow(perSecond[i].Out(0), forces[i].In(0));
    }

    for (int slot = 0; slot < 4; ++slot) {
        auto beh = root.Use(matchedNodes[slot]);
        const int base = slot * 2;
        for (int i = base; i < base + 2; ++i) {
            root.Share(forces[i].Pin(2), beh.Pin(2));
            root.Flow(beh.Out(0), keepActive[i].In(1));
            root.Flow(beh.Out(1), keepActive[i].In(0));
        }
    }

    auto submitted = m_Behaviors.Apply(
        "BallSticky.BallNav",
        BML::Behavior::EditOwnership::Submission,
        BML::Behavior::On(*ballNavGraph, edit));
    if (!submitted) {
        ctx.Log().Warn("Failed to apply BallSticky Ball Navigation edit: " +
                       submitted.GetStatus().Message);
        return;
    }
    m_BallNavEdit = std::move(submitted).Value();
    m_StickyForcePort[0] = forcePorts[0];
    m_StickyForcePort[1] = forcePorts[1];
}
