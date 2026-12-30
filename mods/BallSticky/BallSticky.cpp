#include "BallSticky.h"

#include <algorithm>

IMod *BMLEntry(IBML *bml) {
    return new BallSticky(bml);
}

void BMLExit(IMod *mod) {
    delete mod;
}

void BallSticky::OnLoad() {
    m_StickyImpulse = 90.0f;
    m_BML->RegisterBallType("Ball_Sticky.nmo", "sticky", "Sticky", "Ball_Sticky", 10.0f, 0.0f, 1.4f, "Ball", 1.0f, 7.0f, 0.15f, 2.0f);
    m_BML->RegisterModulBall("P_Ball_Sticky", false, 10.0f, 0.0f, 1.4f, "", false, true, false, 0.8f, 7.0f, 2.0f);
    m_BML->RegisterTrafo("P_Trafo_Sticky");

    m_Context = BML::Context(this);
    auto *ck = m_BML->GetCKContext();
    for (auto &ref : m_BallRef) {
        auto *entity = static_cast<CK3dEntity *>(ck->CreateObject(CKCID_3DENTITY, "Ball_Sticky_Ref"));
        if (entity)
            ref = m_Context.Reference(entity->GetID()).ValueOr({});
        if (!ref.Domain || !ck->GetCurrentScene()) {
            if (entity && !ref.Domain)
                ck->DestroyObject(entity);
            ReleaseEntities();
            return;
        }
        ck->GetCurrentScene()->AddObjectToScene(entity);
    }
}

void BallSticky::OnUnload() {
    if (m_BallNavEdit.IsValid() && !m_BallNavEdit.Close())
        GetLogger()->Warn("Could not close BallSticky navigation patch.");
    ReleaseEntities();
}

void BallSticky::ReleaseEntities() {
    for (auto &ref : m_BallRef) {
        if (auto id = m_Context.Resolve(ref))
            m_BML->GetCKContext()->DestroyObject(*id);
        ref = {};
    }
}

void BallSticky::OnProcess() {
    auto *ck = m_BML->GetCKContext();
    auto *curLevel = m_CurLevel.Get(m_Context, ck);
    if (!m_BML->IsIngame() || !curLevel || !m_BallNavEdit.IsValid())
        return;

    auto *ballRef0 = static_cast<CK3dEntity *>(ck->GetObject(m_Context.Resolve(m_BallRef[0]).ValueOr(0)));
    auto *ballRef1 = static_cast<CK3dEntity *>(ck->GetObject(m_Context.Resolve(m_BallRef[1]).ValueOr(0)));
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
            // Other edits may have added or removed locals since the last switch.
            auto positive = m_BallNavEdit.Resolve(m_StickyForcePort[0]);
            auto negative = m_BallNavEdit.Resolve(m_StickyForcePort[1]);
            if (!positive || !negative)
                return;
            auto previous = positive->Get<float>();
            if (!previous || !positive->Set(force))
                return;
            if (!negative->Set(-force)) {
                if (!positive->Set(previous.Value()))
                    GetLogger()->Warn("Could not restore the previous BallSticky force.");
                return;
            }
            m_HasLastSticky = true;
            m_LastSticky = isSticky;
        }
    }
}

void BallSticky::OnLoadScript(const char *, CKBehavior *script) {
    if (!script || !script->GetName() || std::strcmp(script->GetName(), "Gameplay_Ingame"))
        return;
    m_CurLevel = {m_Context, m_BML->GetArrayByName("CurrentLevel")};
    if (m_BallNavEdit.IsValid() && !m_BallNavEdit.Close()) {
        GetLogger()->Warn("Failed to close the previous BallSticky edit.");
        return;
    }
    m_StickyForcePort[0] = {};
    m_StickyForcePort[1] = {};
    m_HasLastSticky = false;
    m_LastSticky = false;

    auto root = m_Context.Behavior().Inspect(m_Context.Reference(script->GetID()).ValueOr({})).ValueOr({});
    auto nav = root.FindUnique("Ball Navigation").ValueOr({}).Inspect();
    if (!nav || !m_Context.Resolve(m_BallRef[0]) || !m_Context.Resolve(m_BallRef[1]))
        return;
    const auto forceNodes = nav->FindAll("SetPhysicsForce");
    BML::NodeView matchedNodes[4];
    for (const auto &node : forceNodes) {
        const auto dir = node.Pin(2).Ref().ValueOr({}).Get<BML_Vec3>();
        if (!dir) {
            GetLogger()->Warn("Could not read a BallSticky force direction.");
            return;
        }

        const auto &value = dir.Value();
        int slot = -1;
        if (value.y == 0.0f && value.z == 0.0f)
            slot = value.x == 1.0f ? 0 : value.x == -1.0f ? 1 : -1;
        if (value.y == 0.0f && value.x == 0.0f)
            slot = value.z == 1.0f ? 2 : value.z == -1.0f ? 3 : -1;
        if (slot < 0)
            continue;
        if (matchedNodes[slot].IsValid()) {
            GetLogger()->Warn("BallSticky found multiple forces in the same direction.");
            return;
        }
        matchedNodes[slot] = node;
    }
    if (std::any_of(std::begin(matchedNodes), std::end(matchedNodes),
                    [](const auto &node) { return !node.IsValid(); })) {
        GetLogger()->Warn("BallSticky needs a force for each horizontal direction.");
        return;
    }

    auto edit = nav->Edit();
    const auto &original = forceNodes.front();
    const auto add = [&edit](CKGUID id) { return edit.Add(BML::Block({id.d1, id.d2})); };
    BML::Port ports[2];
    for (int i = 0; i < 2; ++i) {
        ports[i] = edit.AddLocal("Force", i == 0 ? m_StickyImpulse : -m_StickyImpulse,
                                 BML::Access::ReadWrite);
        auto pos = edit.AddLocal("PosRef", BML::Value::As(BML_BehaviorEntityType(), m_BallRef[i]));
        for (const auto &source : matchedNodes) {
            auto keep = add(VT_LOGICS_KEEPACTIVE);
            auto rate = add(VT_LOGICS_PERSECOND);
            auto impulse = add(PHYSICS_RT_PHYSICSIMPULSE);
            edit.BindTo(ports[i], rate.Pin(0));
            edit.ShareTo(original.Target(), impulse.Target());
            edit.ShareTo(original.Pin(0), impulse.Pin(0));
            edit.BindTo(pos, impulse.Pin(1));
            edit.ShareTo(source.Pin(2), impulse.Pin(2));
            edit.ShareTo(original.Pin(3), impulse.Pin(3));
            edit.BindTo(rate.Pout(0), impulse.Pin(4));
            edit.Flow(source.Out(0), keep.In(1));
            edit.Flow(source.Out(1), keep.In(0));
            edit.Flow(keep.Out(1), rate.In(0));
            edit.Flow(rate.Out(0), impulse.In(0));
        }
    }
    auto patch = m_Context.Behavior().Commit(edit);
    if (!patch) {
        GetLogger()->Warn("Failed to apply BallSticky Ball Navigation edit.");
        return;
    }
    if (!patch->Resolve(ports[0]) || !patch->Resolve(ports[1])) {
        GetLogger()->Warn("Failed to resolve BallSticky force parameters.");
        return;
    }
    m_StickyForcePort[0] = std::move(ports[0]);
    m_StickyForcePort[1] = std::move(ports[1]);
    m_BallNavEdit = patch.Take();
}
