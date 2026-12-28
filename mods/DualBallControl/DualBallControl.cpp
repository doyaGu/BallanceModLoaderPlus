#include "DualBallControl.h"
#include <BML/Behavior/Blocks/Physicalize.hpp>

namespace {
bool RunPhysics(const BML::Behavior::Session &session, const BML::Behavior::Blocks::Physicalize::Options &options,
                int input) {
    // Physicalize also requires an owner for its lifecycle callback.
    const auto owner = session.Reference(options.Target);
    if (!owner)
        return false;
    const auto block = BML::Behavior::Blocks::Physicalize::Make(session, options);
    return block && block.Value().Call(owner.Value(), BML::Behavior::Selector::At(input), BML::Behavior::Ignore());
}

bool Unphysicalize(const BML::Behavior::Session &session, CK3dEntity *target) {
    BML::Behavior::Blocks::Physicalize::Options options;
    options.Target = target;
    return target && RunPhysics(session, options, 1);
}
} // namespace

IMod *BMLEntry(IBML *bml) {
    return new DualBallControl(bml);
}

void BMLExit(IMod *mod) {
    delete mod;
}

void DualBallControl::OnLoad() {
    auto session = BML::Behavior::Session::Open(reinterpret_cast<uintptr_t>(static_cast<IMod *>(this)));
    if (session)
        m_Behaviors = session.Take();
    else
        GetLogger()->Warn("Dual ball control requires a Behavior session.");
    GetConfig()->SetCategoryComment("Misc", "Miscellaneous");

    m_SwitchKey = GetConfig()->GetProperty("Misc", "SwitchKey");
    m_SwitchKey->SetComment("Switch between two balls");
    m_SwitchKey->SetDefaultKey(CKKEY_X);
}

void DualBallControl::OnLoadObject(const char *filename, CKBOOL isMap, const char *masterName, CK_CLASSID filterClass,
                                   CKBOOL addToScene, CKBOOL reuseMeshes, CKBOOL reuseMaterials, CKBOOL dynamic,
                                   XObjectArray *objArray, CKObject *masterObj) {
    if (isMap) {
        ReleaseLevel();
        if (!m_Behaviors)
            return;
        CK3dObject *ps = m_BML->Get3dObjectByName("PS_FourFlames_01_Dual");
        CKGroup *pcs = m_BML->GetGroupByName("PC_Checkpoints");
        CKGroup *prs = m_BML->GetGroupByName("PR_Resetpoints");
        if (ps != nullptr && pcs != nullptr && prs != nullptr) {
            m_DualFlames.emplace_back(m_Behaviors, ps);
            for (int i = 1; i <= pcs->GetObjectCount(); i++) {
                std::string pcname = "PC_TwoFlames_0" + std::to_string(i) + "_Dual";
                CK3dObject *pc = m_BML->Get3dObjectByName(pcname.c_str());
                if (pc != nullptr)
                    m_DualFlames.emplace_back(m_Behaviors, pc);
            }

            for (int i = 1; i <= prs->GetObjectCount(); i++) {
                std::string prname = "PR_Resetpoint_0" + std::to_string(i) + "_Dual";
                CK3dObject *pr = m_BML->Get3dObjectByName(prname.c_str());
                if (pr != nullptr)
                    m_DualResets.emplace_back(m_Behaviors, pr);
            }

            if (!m_DualResets.empty() && m_DualFlames.size() == pcs->GetObjectCount() + 1 &&
                m_DualResets.size() == prs->GetObjectCount()) {
                m_DualActive = true;
                for (const auto &ref : m_DualFlames)
                    if (auto *obj = Resolve(ref)) obj->Show(CKHIDE);
                for (const auto &ref : m_DualResets)
                    if (auto *obj = Resolve(ref)) obj->Show(CKHIDE);
                m_DualBallType = 2;
                m_DepthTestCubes = {m_Behaviors, m_BML->GetGroupByName("DepthTestCubes")};
            }
        }
    }

    if (!strcmp(filename, "3D Entities\\Balls.nmo")) {
        CKDataArray *physBall = m_BML->GetArrayByName("Physicalize_GameBall");
        CancelSwitch();
        m_Balls.clear();
        m_DualBalls.clear();
        m_PhysicsBalls.clear();
        m_TrafoTypes.clear();
        if (!physBall || physBall->GetRowCount() < 3)
            return;
        for (int i = 0; i < physBall->GetRowCount(); i++) {
            const int size = physBall->GetElementStringValue(i, 0, nullptr);
            if (size <= 0)
                return;
            std::string ballName(size + 1, '\0');
            physBall->GetElementStringValue(i, 0, ballName.data());
            ballName.resize(std::strlen(ballName.c_str()));
            CK3dObject *ballObj = m_BML->Get3dObjectByName(ballName.c_str());
            if (!ballObj || ballName.size() < 5)
                return;
            m_Balls.emplace_back(m_Behaviors, ballObj);

            CKDependencies dep;
            dep.Resize(40);
            dep.Fill(0);
            dep.m_Flags = CK_DEPENDENCIES_CUSTOM;
            dep[CKCID_OBJECT] = CK_DEPENDENCIES_COPY_OBJECT_NAME | CK_DEPENDENCIES_COPY_OBJECT_UNIQUENAME;
            dep[CKCID_SCENEOBJECT] = CK_DEPENDENCIES_COPY_SCENEOBJECT_SCENES;
            ballObj = (CK3dObject *) m_BML->GetCKContext()->CopyObject(ballObj, &dep, "_Dual");
            if (!ballObj)
                return;
            m_DualBalls.emplace_back(m_Behaviors, ballObj);

            PhysicsBall phys{};
            phys.surface = ballName + "_Dual_Mesh";
            physBall->GetElementValue(i, 1, &phys.friction);
            physBall->GetElementValue(i, 2, &phys.elasticity);
            physBall->GetElementValue(i, 3, &phys.mass);
            physBall->GetElementValue(i, 5, &phys.linearDamp);
            physBall->GetElementValue(i, 6, &phys.rotDamp);
            m_PhysicsBalls.push_back(phys);

            std::string trafoName = ballName.substr(5);
            std::transform(trafoName.begin(), trafoName.end(), trafoName.begin(), tolower);
            m_TrafoTypes.push_back(trafoName);
        }

        CKAttributeManager *am = m_BML->GetAttributeManager();
        if (!am)
            return;
        CKAttributeType collId = am->GetAttributeTypeByName("Coll Detection ID");
        for (int i : {1, 2}) {
            if (auto *ball = Resolve(m_DualBalls[i])) {
                ball->SetAttribute(collId);
                if (auto *id = ball->GetAttributeParameter(collId))
                    ScriptHelper::SetParamValue(id, i);
            }
        }

        GetLogger()->Info("Created Dual Balls");
    }

    if (!strcmp(filename, "3D Entities\\Gameplay.nmo")) {
        m_Energy = {m_Behaviors, m_BML->GetArrayByName("Energy")};
        m_CurLevel = {m_Behaviors, m_BML->GetArrayByName("CurrentLevel")};
        m_IngameParam = {m_Behaviors, m_BML->GetArrayByName("IngameParameter")};
    }

    if (!strcmp(filename, "3D Entities\\Camera.nmo")) {
        m_CamTarget = {m_Behaviors, m_BML->Get3dEntityByName("Cam_Target")};
        m_CamPos = {m_Behaviors, m_BML->Get3dEntityByName("Cam_Pos")};
        m_InGameCam = {m_Behaviors, m_BML->GetTargetCameraByName("InGameCam")};
    }
}

void DualBallControl::OnPostStartMenu() {
    // Ball registration may replace the transformation slots after LoadScript.
    if (auto *script = m_BML->GetScriptByName("Gameplay_Ingame"))
        OnEditScript_Gameplay_Ingame(script);
}

void DualBallControl::OnLoadScript(const char *filename, CKBehavior *script) {
    if (script && script->GetName() && !strcmp(script->GetName(), "Gameplay_Ingame"))
        OnEditScript_Gameplay_Ingame(script);
}

void DualBallControl::OnEditScript_Gameplay_Ingame(CKBehavior *script) {
    CancelSwitch();
    m_DynamicPos.Reset();
    m_PhysicsNewBall.Reset();
    m_DeactivateBall.Reset();
    m_SetNewBall.Reset();
    m_CurTrafo.Reset();
    m_NearestTrafo.Reset();

    if (!script || !m_Behaviors)
        return;
    auto graph = m_Behaviors.Inspect(script);
    if (!graph)
        return;

    if (auto ballMgr = graph->FindFirst("BallManager")) {
        if (auto dyn = graph->FindNext(*ballMgr, "TT Set Dynamic Position"))
            m_DynamicPos = dyn->Live();
        if (auto bmGraph = graph->Inspect(*ballMgr)) {
            if (auto newBall = bmGraph->FindFirst("New Ball")) {
                if (auto nbGraph = bmGraph->Inspect(*newBall)) {
                    if (auto physics = nbGraph->FindFirst("physicalize new Ball"))
                        m_PhysicsNewBall = physics->Live();
                }
            }
            if (auto deact = bmGraph->FindFirst("Deactivate Ball"))
                m_DeactivateBall = deact->Live();
        }
    }

    if (auto trafoMgr = graph->FindFirst("Trafo Manager")) {
        if (auto tmGraph = graph->Inspect(*trafoMgr)) {
            if (auto setNewBall = tmGraph->FindFirst("set new Ball")) {
                m_SetNewBall = setNewBall->Live();
                if (auto snbGraph = tmGraph->Inspect(*setNewBall)) {
                    if (auto sop = snbGraph->FindFirst("Switch On Parameter"))
                        m_CurTrafo = sop->Pin(0).Live(BML::Behavior::SlotSource::Direct);
                }
            }
            if (auto gnig = tmGraph->FindFirst("Get Nearest In Group"))
                m_NearestTrafo = gnig->Pout(1).Live();
        }
    }
}

void DualBallControl::ResumeCamera() {
    if (m_DynamicPos && !m_DynamicPos.ActivateInput(m_Behaviors, 0))
        GetLogger()->Warn("Could not restore dynamic camera tracking.");
}

void DualBallControl::CancelSwitch() {
    m_Switch.Cancel([this] { ResumeCamera(); });
    m_Switch.Reset();
    m_SwitchBall = {};
}

bool DualBallControl::TransformBalls() {
    const int current = GetCurrentBallType();
    const int dual = m_DualBallType;
    auto *camera = Resolve(m_InGameCam);
    auto *camPos = Resolve(m_CamPos);
    if (!ValidType(current) || !ValidType(dual) || !camPos || !Resolve(m_CamTarget) || !camera ||
        Resolve(m_SwitchBall) != Resolve(m_Balls[current]) ||
        !m_PhysicsNewBall.ReadState(m_Behaviors, BML::Behavior::SlotKind::In, 0) ||
        !m_SetNewBall.ReadState(m_Behaviors, BML::Behavior::SlotKind::In, 0))
        return false;

    auto before = m_CurTrafo.ReadAs<std::string>(m_Behaviors);
    if (!before)
        return false;
    auto *ball = Resolve(m_Balls[current]);
    auto *other = Resolve(m_DualBalls[dual]);
    if (!ball || !other)
        return false;
    const VxMatrix original = ball->GetWorldMatrix();
    const VxMatrix destination = other->GetWorldMatrix();
    ball->GetPosition(&m_From);
    other->GetPosition(&m_To);
    camera->GetPosition(&m_CameraPosition, camPos);

    bool primaryReleased = false;
    const bool switched = BallSwitch::Commit(
        [&] { return m_CurTrafo.Write(m_Behaviors, m_TrafoTypes[dual]); },
        [&] {
            primaryReleased = Unphysicalize(m_Behaviors, Resolve(m_SwitchBall));
            return primaryReleased && ReleaseDualBall();
        },
        [&] {
            auto *primary = Resolve(m_SwitchBall);
            auto *next = Resolve(m_DualBalls[current]);
            if (!primary || !next)
                return false;
            primary->SetWorldMatrix(destination);
            m_DualBallType = current;
            next->SetWorldMatrix(original);
            return PhysicalizeDualBall();
        },
        [&] { return m_SetNewBall.ActivateInput(m_Behaviors, 0); },
        [&](bool released, bool swapped) {
            bool ok = !swapped || ReleaseDualBall();
            if (released) {
                if (auto *primary = Resolve(m_SwitchBall))
                    primary->SetWorldMatrix(original);
                else
                    ok = false;
                m_DualBallType = dual;
                if (auto *secondary = Resolve(m_DualBalls[dual])) {
                    secondary->SetWorldMatrix(destination);
                    ok = PhysicalizeDualBall() && ok;
                } else {
                    ok = false;
                }
            }
            ok = m_CurTrafo.Write(m_Behaviors, before.Value()) && ok;
            if (primaryReleased)
                ok = m_PhysicsNewBall.ActivateInput(m_Behaviors, 0, true, true) && ok;
            if (!ok)
                GetLogger()->Warn("Could not fully restore both balls after a failed switch.");
        });
    if (!switched)
        return false;

    if (auto *mm = m_BML->GetMessageManager()) {
        auto deactivate = mm->AddMessageType("BallNav deactivate");
        for (const char *name : {"All_Gameplay", "All_Sound"}) {
            if (auto *group = m_BML->GetGroupByName(name))
                mm->SendMessageSingle(deactivate, group);
        }
    }
    return true;
}

void DualBallControl::OnProcess() {
    if (!m_DualActive || !m_BML->IsPlaying())
        return;
    auto *time = m_BML->GetTimeManager();
    if (!time) {
        CancelSwitch();
        return;
    }
    const auto tick = time->GetMainTickCount();
    auto *input = m_BML->GetInputManager();
    if (m_Switch.Idle() && m_BallNavActive && m_SwitchKey && input &&
        input->IsKeyPressed(m_SwitchKey->GetKey()) && m_NearestTrafo && m_DynamicPos) {
        const auto nearest = m_NearestTrafo.ReadAs<float>(m_Behaviors);
        if (nearest && nearest.Value() > 4.3f)
            m_Switch.Begin(tick);
    }
    m_Switch.Advance(tick, time->GetLastDeltaTime(),
        [&] {
            const int current = GetCurrentBallType();
            if (!ValidType(current) || !ValidType(m_DualBallType))
                return false;
            m_SwitchBall = m_Balls[current];
            return static_cast<bool>(m_DynamicPos.ActivateInput(m_Behaviors, 1));
        },
        [&] { return TransformBalls(); },
        [&](float progress) {
            auto *camTarget = Resolve(m_CamTarget);
            auto *camera = Resolve(m_InGameCam);
            auto *camPos = Resolve(m_CamPos);
            if (!camTarget || !camera || !camPos)
                return false;
            VxVector target = (m_From - m_To) * progress + m_To;
            camTarget->SetPosition(&target);
            camera->SetPosition(&m_CameraPosition, camPos);
            return true;
        },
        [&] { ResumeCamera(); });

    auto *cm = m_BML->GetCollisionManager();
    auto *cubes = Resolve(m_DepthTestCubes);
    if (!cm || !cubes || !ValidType(m_DualBallType) || !m_DeactivateBall)
        return;
    const auto active = m_DeactivateBall.IsActive(m_Behaviors);
    if (!active || active.Value())
        return;
    auto *dual = Resolve(m_DualBalls[m_DualBallType]);
    if (!dual)
        return;
    for (int i = 0; i < cubes->GetObjectCount(); ++i) {
        auto *cube = CK3dEntity::Cast(cubes->GetObject(i));
        if (cube && !cube->IsToBeDeleted() && cm->BoxBoxIntersection(cube, false, true, dual, false, true)) {
            (void)m_DeactivateBall.ActivateInput(m_Behaviors, 0);
            break;
        }
    }
}

bool DualBallControl::ValidType(int type) const {
    return type >= 0 && static_cast<size_t>(type) < m_DualBalls.size() &&
           static_cast<size_t>(type) < m_Balls.size() && static_cast<size_t>(type) < m_TrafoTypes.size() &&
           static_cast<size_t>(type) < m_PhysicsBalls.size() && Resolve(m_DualBalls[type]) && Resolve(m_Balls[type]);
}

int DualBallControl::GetCurrentBallType() {
    auto *level = Resolve(m_CurLevel);
    auto *ball = level ? level->GetElementObject(0, 1) : nullptr;
    if (ball) {
        for (auto i = 0u; i < m_Balls.size(); i++)
            if (Resolve(m_Balls[i]) == ball)
                return static_cast<int>(i);
    }
    return -1;
}

bool DualBallControl::ReleaseDualBall() {
    if (m_DualBallType < 0 || static_cast<size_t>(m_DualBallType) >= m_DualBalls.size())
        return false;
    auto *ball = Resolve(m_DualBalls[m_DualBallType]);
    if (!ball || !Unphysicalize(m_Behaviors, ball))
        return false;
    if (auto *live = Resolve(m_DualBalls[m_DualBallType])) {
        live->Show(CKHIDE);
        return true;
    }
    return false;
}

bool DualBallControl::PhysicalizeDualBall() {
    if (!ValidType(m_DualBallType))
        return false;
    auto *ball = Resolve(m_DualBalls[m_DualBallType]);
    if (!ball)
        return false;
    const auto &phys = m_PhysicsBalls[m_DualBallType];
    BML::Behavior::Blocks::Physicalize::Options options;
    options.Target = ball;
    options.Geometry = BML::Behavior::Blocks::Physicalize::Shape::Ball;
    options.Friction = phys.friction;
    options.Elasticity = phys.elasticity;
    options.Mass = phys.mass;
    options.LinearDamping = phys.linearDamp;
    options.RotationalDamping = phys.rotDamp;
    options.CollisionSurface = phys.surface;
    if (!RunPhysics(m_Behaviors, options, 0))
        return false;
    if (auto *live = Resolve(m_DualBalls[m_DualBallType])) {
        live->Show();
        return true;
    }
    return false;
}

bool DualBallControl::ResetDualBallMatrix() {
    int sector = 0;
    auto *param = Resolve(m_IngameParam);
    if (!ValidType(m_DualBallType) || !param || !param->GetElementValue(0, 1, &sector) ||
        sector < 1 || static_cast<size_t>(sector) > m_DualResets.size())
        return false;
    auto *reset = Resolve(m_DualResets[sector - 1]);
    auto *ball = Resolve(m_DualBalls[m_DualBallType]);
    if (!reset || !ball)
        return false;
    ball->SetWorldMatrix(reset->GetWorldMatrix());
    return true;
}

void DualBallControl::OnStartLevel() {
    if (m_DualActive) {
        m_BML->AddTimer(1ul, [this, generation = m_Switch.Generation(), owner = std::weak_ptr<int>(m_Lifetime)] {
            if (!owner.expired() && generation == m_Switch.Generation() && m_DualActive && ResetDualBallMatrix())
                PhysicalizeDualBall();
        });
    }
}

void DualBallControl::OnBallOff() {
    if (!m_DualActive)
        return;
    CancelSwitch();
    int lives = 0;
    if (auto *energy = Resolve(m_Energy))
        energy->GetElementValue(0, 1, &lives);
    m_BML->AddTimer(1000.0f, [this, lives, generation = m_Switch.Generation(), owner = std::weak_ptr<int>(m_Lifetime)] {
        if (owner.expired() || generation != m_Switch.Generation() || !m_DualActive)
            return;
        if (ReleaseDualBall() && lives > 0 && ResetDualBallMatrix())
            PhysicalizeDualBall();
    });
}

void DualBallControl::OnPostResetLevel() {
    CancelSwitch();
    m_BallNavActive = false;
    if (m_DualActive) {
        ReleaseDualBall();
        m_DualBallType = 2;
    }
}

void DualBallControl::ReleaseLevel() {
    CancelSwitch();
    if (m_DualActive)
        ReleaseDualBall();
    m_DualActive = false;
    m_BallNavActive = false;
    m_DepthTestCubes = {};
    m_DualBallType = 2;
    m_DualResets.clear();
    m_DualFlames.clear();
}

void DualBallControl::OnUnload() {
    m_Lifetime.reset();
    ReleaseLevel();
    m_Behaviors.Reset();
}

void DualBallControl::OnPostLoadLevel() {
    if (m_DualActive) {
        CKDependencies dep;
        dep.Resize(40);
        dep.Fill(0);
        dep.m_Flags = CK_DEPENDENCIES_CUSTOM;
        dep[CKCID_OBJECT] = CK_DEPENDENCIES_COPY_OBJECT_NAME | CK_DEPENDENCIES_COPY_OBJECT_UNIQUENAME;
        dep[CKCID_SCENEOBJECT] = CK_DEPENDENCIES_COPY_SCENEOBJECT_SCENES;
        dep[CKCID_BEOBJECT] = CK_DEPENDENCIES_COPY_BEOBJECT_SCRIPTS;

        CK3dEntity *flame = m_BML->Get3dEntityByName("PS_FourFlames_Flame_A");
        CKGroup *allLevel = m_BML->GetGroupByName("All_Level");
        CKScene *scene = m_BML->GetCKContext()->GetCurrentScene();

        if (!flame || !allLevel || !scene || m_DualFlames.empty())
            return;
        int counter = 0;
        auto createFlame = [this, &counter, flame, &dep, allLevel, scene]() {
            std::string suffix = "_Dual_" + std::to_string(counter++);
            auto *newFlame = (CK3dEntity *) m_BML->GetCKContext()->CopyObject(flame, &dep, (CKSTRING) suffix.c_str());
            if (!newFlame)
                return newFlame;
            scene->Activate(newFlame, false);
            allLevel->AddObject(newFlame);
            for (int i = 0; i < newFlame->GetScriptCount(); i++)
                scene->Activate(newFlame->GetScript(i), true);
            return newFlame;
        };

        auto place = [&](VxVector &position, size_t index) {
            if (auto *copy = createFlame()) {
                if (auto *base = Resolve(m_DualFlames[index]))
                    copy->SetPosition(&position, base);
            }
        };
        VxVector vec(7.3338f, 2.0526f, 6.1448f);
        place(vec, 0);
        vec.Set(-7.2214f, 2.0526f, 6.1448f);
        place(vec, 0);
        vec.Set(-7.2214f, 2.0526f, -6.1318f);
        place(vec, 0);
        vec.Set(7.3338f, 2.0526f, -6.1318f);
        place(vec, 0);

        VxVector vec1(0.0400f, 2.0526f, -6.9423f);
        VxVector vec2(0.0392f, 2.0526f, 7.0605f);
        for (auto i = 1u; i < m_DualFlames.size(); i++) {
            place(vec1, i);
            place(vec2, i);
        }
    }
}