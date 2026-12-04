#include "DualBallControl.h"

#include <BML/Behavior/Blocks/Physicalize.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <string_view>

using namespace std::chrono_literals;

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

const char *StringCell(CKDataArray &array, int row, int column) {
    if (row < 0 || row >= array.GetRowCount() || column < 0 || column >= array.GetColumnCount() ||
        array.GetColumnType(column) != CKARRAYTYPE_STRING)
        return nullptr;
    CKSTRING text = nullptr;
    return array.GetElementValue(row, column, &text) ? text : nullptr;
}

template <class T>
BML::Engine::ObjectRef<T> ToRef(const BML::Context &ctx, T *ptr) {
    if (!ptr)
        return {};
    auto r = BML::Engine::ReferenceObject(ctx, ptr);
    return r ? BML::Engine::ObjectRef<T>(r.Value()) : BML::Engine::ObjectRef<T>{};
}

bool RunPhysics(BML::Behavior::Session &s, const BML::Context &c,
                BML::Behavior::Blocks::Physicalize::Options o, int input = 0) {
    if (!s) {
        auto opened = BML::Behavior::Session::Open(c);
        if (!opened)
            return false;
        s = std::move(opened).Value();
    }
    const auto block = BML::Behavior::Blocks::Physicalize::Make(s, std::move(o));
    return block && block.Value().Call(
        BML::Behavior::Selector::At(input), BML::Behavior::Ignore());
}

bool Unphysicalize(BML::Behavior::Session &s, const BML::Context &c, CK3dEntity *target) {
    BML::Behavior::Blocks::Physicalize::Options o;
    o.Target = target;
    o.Fixed = false;
    o.Friction = .7f;
    o.Elasticity = .4f;
    o.Mass = 1.0f;
    o.StartFrozen = false;
    o.EnableCollision = true;
    o.CalculateMassCenter = false;
    o.LinearDamping = .1f;
    o.RotationalDamping = .1f;
    return target && RunPhysics(s, c, std::move(o), 1);
}

bool PhysicalizeBall(BML::Behavior::Session &s, const BML::Context &c, CK3dEntity *target,
                     float friction, float elasticity, float mass, float linear, float rotational,
                     const char *surface) {
    BML::Behavior::Blocks::Physicalize::Options o;
    o.Target = target;
    o.Fixed = false;
    o.Friction = friction;
    o.Elasticity = elasticity;
    o.Mass = mass;
    o.StartFrozen = false;
    o.EnableCollision = true;
    o.CalculateMassCenter = false;
    o.LinearDamping = linear;
    o.RotationalDamping = rotational;
    o.CollisionSurface = surface ? surface : "";
    o.Geometry = BML::Behavior::Blocks::Physicalize::Shape::Ball;
    o.Radius = 2.0f;
    return target && RunPhysics(s, c, std::move(o));
}
} // namespace

BML_DEFINE_MOD(DualBallControl, {
    .Id = "DualBallControl",
    .Name = "Dual Ball Control",
    .Version = BML_VERSION,
    .Author = "Zzq_203 & Gamepiaynmo",
    .Description = "Support loading dual ball maps.",
    .MinimumLoaderVersion = BML_VERSION,
})

void DualBallControl::OnLoad(const BML::Context &ctx) {
    auto cfg = ctx.Config();
    (void)cfg.SetCategoryComment("Misc", "Miscellaneous");
    m_SwitchKey = cfg.Key("Misc", "SwitchKey", BML::Key::X, "Switch between two balls");

    auto events = ctx.Events();
    (void)events.OnLoadObject(
        [this](const BML::Context &c, const BML::Mod::LoadObjectEvent &event) {
            if (event.IsMap) {
                ReleaseLevel();
                CK3dObject *ps = BML::Engine::TryFind<CK3dObject>(c, "PS_FourFlames_01_Dual");
                CKGroup *pcs = BML::Engine::TryFind<CKGroup>(c, "PC_Checkpoints");
                CKGroup *prs = BML::Engine::TryFind<CKGroup>(c, "PR_Resetpoints");
                if (m_DualBalls.size() >= 3 && ps && pcs && prs) {
                    m_DualFlames.push_back(ps);
                    for (int i = 1; i <= pcs->GetObjectCount(); i++) {
                        std::string pcname = "PC_TwoFlames_0" + std::to_string(i) + "_Dual";
                        CK3dObject *pc = BML::Engine::TryFind<CK3dObject>(c, pcname);
                        if (pc != nullptr)
                            m_DualFlames.push_back(pc);
                    }

                    for (int i = 1; i <= prs->GetObjectCount(); i++) {
                        std::string prname = "PR_Resetpoint_0" + std::to_string(i) + "_Dual";
                        CK3dObject *pr = BML::Engine::TryFind<CK3dObject>(c, prname);
                        if (pr != nullptr)
                            m_DualResets.push_back(pr);
                    }

                    if (m_DualFlames.size() == pcs->GetObjectCount() + 1 &&
                        m_DualResets.size() == prs->GetObjectCount()) {
                        m_DualActive = true;
                        for (CK3dObject *obj : m_DualFlames)
                            obj->Show(CKHIDE);
                        for (CK3dObject *obj : m_DualResets)
                            obj->Show(CKHIDE);
                        m_DualBallType = 2;
                        m_DepthTestCubes =
                            BML::Engine::FindRef<CKGroup>(c, "DepthTestCubes").ValueOr({});
                    }
                }
            }

            if (ResourceIs(event.Filename, "3D Entities\\Balls.nmo")) {
                auto *engine = BML::Engine::BorrowContext(c).ValueOr(nullptr);
                auto *physBall = BML::Engine::TryFind<CKDataArray>(c, "Physicalize_GameBall");
                if (!engine || !physBall)
                    return;

                std::vector<CK3dObject *> balls;
                std::vector<CK3dObject *> copies;
                std::vector<PhysicsBall> physics;
                std::vector<std::string> trafos;
                struct DeleteCopies {
                    CKContext *Engine;
                    std::vector<CK3dObject *> &Copies;
                    bool Keep = false;
                    ~DeleteCopies() {
                        if (!Keep) {
                            for (auto *copy : Copies)
                                Engine->DestroyObject(copy);
                        }
                    }
                } cleanup{engine, copies};
                copies.reserve(physBall->GetRowCount());
                for (int i = 0; i < physBall->GetRowCount(); i++) {
                    const char *name = StringCell(*physBall, i, 0);
                    if (!name || !*name)
                        continue;
                    const std::string ballName(name);
                    auto *ball = BML::Engine::TryFind<CK3dObject>(c, name);
                    if (!ball || ballName.size() < 5) {
                        c.Log().Warn("Could not find a ball for DualBallControl.");
                        return;
                    }

                    CKDependencies dep;
                    dep.Resize(40);
                    dep.Fill(0);
                    dep.m_Flags = CK_DEPENDENCIES_CUSTOM;
                    dep[CKCID_OBJECT] =
                        CK_DEPENDENCIES_COPY_OBJECT_NAME | CK_DEPENDENCIES_COPY_OBJECT_UNIQUENAME;
                    dep[CKCID_SCENEOBJECT] = CK_DEPENDENCIES_COPY_SCENEOBJECT_SCENES;
                    auto *copy = static_cast<CK3dObject *>(engine->CopyObject(ball, &dep, "_Dual"));
                    if (!copy) {
                        c.Log().Warn("Could not copy a ball for DualBallControl.");
                        return;
                    }
                    copies.push_back(copy);
                    balls.push_back(ball);

                    PhysicsBall phys{};
                    phys.surface = ballName + "_Dual_Mesh";
                    physBall->GetElementValue(i, 1, &phys.friction);
                    physBall->GetElementValue(i, 2, &phys.elasticity);
                    physBall->GetElementValue(i, 3, &phys.mass);
                    physBall->GetElementValue(i, 5, &phys.linearDamp);
                    physBall->GetElementValue(i, 6, &phys.rotDamp);
                    physics.push_back(std::move(phys));

                    std::string trafoName = ballName.substr(5);
                    std::transform(trafoName.begin(), trafoName.end(), trafoName.begin(),
                                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                    trafos.push_back(std::move(trafoName));
                }

                if (copies.size() < 3 ||
                    !BML::Engine::SetAttributeInt(*engine, copies[1], "Coll Detection ID", 1) ||
                    !BML::Engine::SetAttributeInt(*engine, copies[2], "Coll Detection ID", 2)) {
                    c.Log().Warn("Could not set collision detection IDs for DualBallControl.");
                    return;
                }
                cleanup.Keep = true;
                m_Balls = std::move(balls);
                m_DualBalls = std::move(copies);
                m_PhysicsBalls = std::move(physics);
                m_TrafoTypes = std::move(trafos);

                c.Log().Info("Created Dual Balls");
            }

            if (ResourceIs(event.Filename, "3D Entities\\Gameplay.nmo")) {
                m_Energy = BML::Engine::FindRef<CKDataArray>(c, "Energy").ValueOr({});
                m_CurLevel = BML::Engine::FindRef<CKDataArray>(c, "CurrentLevel").ValueOr({});
                m_IngameParam = BML::Engine::FindRef<CKDataArray>(c, "IngameParameter").ValueOr({});
            }

            if (ResourceIs(event.Filename, "3D Entities\\Camera.nmo")) {
                m_CamMF = BML::Engine::FindRef<CK3dEntity>(c, "Cam_MF").ValueOr({});
                m_CamTarget = BML::Engine::FindRef<CK3dEntity>(c, "Cam_Target").ValueOr({});
                m_CamPos = BML::Engine::FindRef<CK3dEntity>(c, "Cam_Pos").ValueOr({});
                m_InGameCam = BML::Engine::FindRef<CKTargetCamera>(c, "InGameCam").ValueOr({});
            }
        });

    (void)events.OnLoadScript(
        [this](const BML::Context &c, const BML::Mod::LoadScriptEvent &event) {
            auto borrowed = BML::Engine::BorrowObject<CKBehavior>(c, event.Script);
            if (!borrowed)
                return;
            auto *script = borrowed.Value();
            if (script->GetName() && !std::strcmp(script->GetName(), "Gameplay_Ingame"))
                OnEditScript_Gameplay_Ingame(c, script);
        });

    (void)events.OnPostLoadLevel([this](const BML::Context &c) { HandlePostLoadLevel(c); });
    (void)events.OnStartLevel([this](const BML::Context &c) {
        if (m_DualActive) {
            (void)c.Timers().AfterTicks(1, [this, level = m_LevelGeneration](const BML::Context &tickCtx) {
                if (level == m_LevelGeneration && m_DualActive && ResetDualBallMatrix(tickCtx))
                    PhysicalizeDualBall(tickCtx);
            });
        }
    });

    (void)events.OnBallNavActive([this] { m_BallNavActive = true; });
    (void)events.OnBallNavInactive([this] { m_BallNavActive = false; });

    (void)events.OnPostResetLevel([this](const BML::Context &c) {
        ++m_LevelGeneration;
        m_SwitchProgress = 0.0f;
        if (m_DualActive) {
            ReleaseDualBall(c);
            m_DualBallType = 2;
        }
    });

    auto exitCleanup = [this](const BML::Context &c) {
        if (m_DualActive) {
            ReleaseDualBall(c);
            ReleaseLevel();
        }
    };
    (void)events.OnPostExitLevel(exitCleanup);
    (void)events.OnPostNextLevel(exitCleanup);

    (void)events.OnBallOff([this](const BML::Context &c) {
        if (!m_DualActive)
            return;
        auto *energy = BML::Engine::Borrow(c, m_Energy).ValueOr(nullptr);
        if (!energy)
            return;
        int lifes = 0;
        energy->GetElementValue(0, 1, &lifes);
        (void)c.Timers().After(1000ms, [this, lifes, level = m_LevelGeneration](const BML::Context &tc) {
            if (level != m_LevelGeneration || !m_DualActive)
                return;
            ReleaseDualBall(tc);
            if (lifes > 0 && ResetDualBallMatrix(tc))
                PhysicalizeDualBall(tc);
        });
    });
}

void DualBallControl::OnEditScript_Gameplay_Ingame(const BML::Context &ctx, CKBehavior *script) {
    m_DynamicPos.Reset();
    m_PhysicsNewBall.Reset();
    m_DeactivateBall.Reset();
    m_SetNewBall.Reset();
    m_CurTrafo.Reset();
    m_NearestTrafo.Reset();

    if (!script)
        return;
    if (!m_Behaviors) {
        auto opened = BML::Behavior::Session::Open(ctx);
        if (!opened) {
            ctx.Log().Warn("Failed to open Behavior session for DualBallControl: " +
                           opened.GetStatus().Message);
            return;
        }
        m_Behaviors = std::move(opened).Value();
    }

    auto graph = m_Behaviors.Inspect(script);
    if (!graph) {
        ctx.Log().Warn("Failed to inspect Gameplay_Ingame for DualBallControl: " +
                       graph.GetStatus().Message);
        return;
    }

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

void DualBallControl::OnProcess(const BML::Context &ctx) {
    if (!(ctx.Gameplay().IsPlaying() && m_DualActive))
        return;

    auto *depthTestCubes = BML::Engine::Borrow(ctx, m_DepthTestCubes).ValueOr(nullptr);
    auto *engine = BML::Engine::BorrowContext(ctx).ValueOr(nullptr);
    if (!engine)
        return;

    if (m_Behaviors && m_NearestTrafo && m_DynamicPos && ctx.Input().IsKeyPressed(m_SwitchKey.Get()) &&
        m_SwitchProgress <= 0 && m_BallNavActive &&
        m_NearestTrafo.ReadAs<float>(m_Behaviors).ValueOr(0.0f) > 4.3f) {
        auto t1 = ctx.Timers().AfterTicks(2, [this, level = m_LevelGeneration](const BML::Context &c2) {
            if (level != m_LevelGeneration || !m_DualActive)
                return;
            auto *curLevel = BML::Engine::Borrow(c2, m_CurLevel).ValueOr(nullptr);
            if (!curLevel || !m_Behaviors || !m_DynamicPos)
                return;
            auto *curBall = CK3dEntity::Cast(curLevel->GetElementObject(0, 1));
            if (!curBall)
                return;

            auto t2 = c2.Timers().AfterTicks(
                1, [this, level, curBallRef = ToRef(c2, curBall)](const BML::Context &c3) {
                    if (level != m_LevelGeneration || !m_DualActive)
                        return;
                    auto *ballPtr = BML::Engine::Borrow(c3, curBallRef).ValueOr(nullptr);
                    auto *inGameCam = BML::Engine::Borrow(c3, m_InGameCam).ValueOr(nullptr);
                    auto *camPos = BML::Engine::Borrow(c3, m_CamPos).ValueOr(nullptr);
                    if (!ballPtr || !inGameCam || !camPos || !m_Behaviors || !m_CurTrafo ||
                        !m_SetNewBall) {
                        if (m_Behaviors && m_DynamicPos)
                            (void)m_DynamicPos.ActivateInput(m_Behaviors, 0);
                        m_SwitchProgress = 0.0f;
                        return;
                    }

                    const int currentType = GetCurrentBallType(c3);
                    if (currentType < 0 || m_DualBallType < 0 ||
                        static_cast<std::size_t>(currentType) >= m_DualBalls.size() ||
                        static_cast<std::size_t>(m_DualBallType) >= m_DualBalls.size() ||
                        static_cast<std::size_t>(m_DualBallType) >= m_TrafoTypes.size() ||
                        !m_PhysicsNewBall.ReadState(m_Behaviors, BML::Behavior::SlotKind::In, 0)) {
                        (void)m_DynamicPos.ActivateInput(m_Behaviors, 0);
                        return;
                    }

                    const auto previousTrafo = m_CurTrafo.ReadAs<std::string>(m_Behaviors);
                    if (!previousTrafo || !m_CurTrafo.Write(m_Behaviors, m_TrafoTypes[m_DualBallType])) {
                        (void)m_DynamicPos.ActivateInput(m_Behaviors, 0);
                        c3.Log().Warn("Could not write the DualBallControl ball transformation.");
                        return;
                    }

                    CK3dEntity *dualBall = m_DualBalls[m_DualBallType];
                    VxMatrix dualMatrix = ballPtr->GetWorldMatrix();
                    VxMatrix matrix = dualBall->GetWorldMatrix();
                    VxVector position, dualPosition, camPosition;
                    ballPtr->GetPosition(&dualPosition);
                    dualBall->GetPosition(&position);
                    inGameCam->GetPosition(&camPosition, camPos);

                    const auto restoreBall = [&] {
                        const auto restored = m_CurTrafo.Write(m_Behaviors, previousTrafo.Value());
                        const auto physicalized =
                            m_PhysicsNewBall.ActivateInput(m_Behaviors, 0, true, true);
                        (void)m_DynamicPos.ActivateInput(m_Behaviors, 0);
                        return restored && physicalized;
                    };
                    if (!Unphysicalize(m_Behaviors, c3, ballPtr) || !ReleaseDualBall(c3)) {
                        if (!restoreBall())
                            c3.Log().Warn("Could not fully restore the original DualBallControl balls.");
                        else
                            c3.Log().Warn("Could not release both balls for the DualBallControl switch.");
                        return;
                    }
                    ballPtr->SetWorldMatrix(matrix);
                    if (!m_SetNewBall.ActivateInput(m_Behaviors, 0)) {
                        ballPtr->SetWorldMatrix(dualMatrix);
                        const bool dualRestored = PhysicalizeDualBall(c3);
                        if (!restoreBall() || !dualRestored)
                            c3.Log().Warn("Could not fully restore the original DualBallControl balls.");
                        else
                            c3.Log().Warn("Could not activate the DualBallControl ball transformation.");
                        return;
                    }

                    if (auto *engine = BML::Engine::BorrowContext(c3).ValueOr(nullptr)) {
                        if (auto *messages = engine->GetMessageManager()) {
                            const auto deactivate = messages->AddMessageType("BallNav deactivate");
                            messages->SendMessageSingle(
                                deactivate, BML::Engine::TryFind<CKGroup>(c3, "All_Gameplay"));
                            messages->SendMessageSingle(
                                deactivate, BML::Engine::TryFind<CKGroup>(c3, "All_Sound"));
                        }
                    }
                    m_DualBallType = currentType;
                    m_DualBalls[currentType]->SetWorldMatrix(dualMatrix);
                    PhysicalizeDualBall(c3);
                    m_SwitchProgress = 1.0f;

                    auto t3 = c3.Timers().EveryTicks(
                        1, [this, level, position, dualPosition, camPosition](const BML::Context &c4) {
                            if (level != m_LevelGeneration || !m_DualActive)
                                return false;
                            auto *camTarget = BML::Engine::Borrow(c4, m_CamTarget).ValueOr(nullptr);
                            auto *cam = BML::Engine::Borrow(c4, m_InGameCam).ValueOr(nullptr);
                            auto *cPos = BML::Engine::Borrow(c4, m_CamPos).ValueOr(nullptr);
                            auto *eng = BML::Engine::BorrowContext(c4).ValueOr(nullptr);
                            if (!camTarget || !cam || !cPos || !m_Behaviors || !m_DynamicPos ||
                                !eng) {
                                if (m_Behaviors && m_DynamicPos)
                                    (void)m_DynamicPos.ActivateInput(m_Behaviors, 0);
                                m_SwitchProgress = 0.0f;
                                return false;
                            }

                            if (m_SwitchProgress < 0) {
                                m_SwitchProgress = 0.0f;
                                camTarget->SetPosition(&position);
                                cam->SetPosition(&camPosition, cPos);

                                (void)m_DynamicPos.ActivateInput(m_Behaviors, 0);
                                return false;
                            }
                            float progress = m_SwitchProgress * m_SwitchProgress * m_SwitchProgress;
                            VxVector midPos = (dualPosition - position) * progress + position;
                            camTarget->SetPosition(&midPos);
                            cam->SetPosition(&camPosition, cPos);

                            m_SwitchProgress -= eng->GetTimeManager()->GetLastDeltaTime() / 200;
                            return true;
                        });
                    if (!t3) {
                        m_SwitchProgress = 0.0f;
                        if (m_Behaviors && m_DynamicPos)
                            (void)m_DynamicPos.ActivateInput(m_Behaviors, 0);
                        c3.Log().Warn(
                            std::string("Failed to schedule ball switch camera interpolation: ") +
                            std::string(t3.Error().Text()));
                    }
                });
            if (!t2) {
                c2.Log().Warn(std::string("Failed to schedule ball switch transform step: ") +
                              std::string(t2.Error().Text()));
                return;
            }
            if (!m_DynamicPos.ActivateInput(m_Behaviors, 1))
                (void)t2.Value().Cancel();
        });
        if (!t1) {
            ctx.Log().Warn(std::string("Failed to schedule ball switch timer: ") +
                           std::string(t1.Error().Text()));
        }
    }

    if (m_Behaviors && m_DeactivateBall && depthTestCubes &&
        !m_DeactivateBall.IsActive(m_Behaviors).ValueOr(true)) {
        CKCollisionManager *cm =
            static_cast<CKCollisionManager *>(engine->GetManagerByGuid(COLLISION_MANAGER_GUID));
        for (int i = 0; i < depthTestCubes->GetObjectCount(); i++) {
            if (cm->BoxBoxIntersection(static_cast<CK3dEntity *>(depthTestCubes->GetObject(i)),
                                       false, true, m_DualBalls[m_DualBallType], false, true)) {
                (void)m_DeactivateBall.ActivateInput(m_Behaviors, 0);
            }
        }
    }
}

int DualBallControl::GetCurrentSector(const BML::Context &ctx) {
    int sector = 0;
    if (auto *ingameParam = BML::Engine::Borrow(ctx, m_IngameParam).ValueOr(nullptr))
        ingameParam->GetElementValue(0, 1, &sector);
    return sector;
}

int DualBallControl::GetCurrentBallType(const BML::Context &ctx) {
    auto *curLevel = BML::Engine::Borrow(ctx, m_CurLevel).ValueOr(nullptr);
    if (!curLevel)
        return -1;
    auto *ball = static_cast<CK3dObject *>(curLevel->GetElementObject(0, 1));
    for (auto i = 0u; i < m_Balls.size(); i++)
        if (m_Balls[i] == ball)
            return static_cast<int>(i);
    return -1;
}

bool DualBallControl::ReleaseDualBall(const BML::Context &ctx) {
    CK3dObject *ball = m_DualBalls[m_DualBallType];
    if (!Unphysicalize(m_Behaviors, ctx, ball))
        return false;
    ball->Show(CKHIDE);
    return true;
}

bool DualBallControl::PhysicalizeDualBall(const BML::Context &ctx) {
    CK3dObject *ball = m_DualBalls[m_DualBallType];
    PhysicsBall &phys = m_PhysicsBalls[m_DualBallType];
    if (!PhysicalizeBall(m_Behaviors, ctx, ball, phys.friction, phys.elasticity, phys.mass,
                         phys.linearDamp, phys.rotDamp, phys.surface.c_str()))
        return false;
    ball->Show();
    return true;
}

bool DualBallControl::ResetDualBallMatrix(const BML::Context &ctx) {
    const int sector = GetCurrentSector(ctx);
    if (sector < 1 || static_cast<std::size_t>(sector) > m_DualResets.size() ||
        m_DualBallType < 0 || static_cast<std::size_t>(m_DualBallType) >= m_DualBalls.size())
        return false;
    CK3dObject *reset = m_DualResets[sector - 1];
    CK3dObject *ball = m_DualBalls[m_DualBallType];
    if (!reset || !ball)
        return false;
    ball->SetWorldMatrix(reset->GetWorldMatrix());
    return true;
}

void DualBallControl::ReleaseLevel() {
    ++m_LevelGeneration;
    m_DualActive = false;
    m_SwitchProgress = 0.0f;
    m_DualResets.clear();
    m_DualFlames.clear();
}

void DualBallControl::HandlePostLoadLevel(const BML::Context &ctx) {
    if (!m_DualActive)
        return;

    CKDependencies dep;
    dep.Resize(40);
    dep.Fill(0);
    dep.m_Flags = CK_DEPENDENCIES_CUSTOM;
    dep[CKCID_OBJECT] = CK_DEPENDENCIES_COPY_OBJECT_NAME | CK_DEPENDENCIES_COPY_OBJECT_UNIQUENAME;
    dep[CKCID_SCENEOBJECT] = CK_DEPENDENCIES_COPY_SCENEOBJECT_SCENES;
    dep[CKCID_BEOBJECT] = CK_DEPENDENCIES_COPY_BEOBJECT_SCRIPTS;

    CK3dEntity *flame = BML::Engine::TryFind<CK3dEntity>(ctx, "PS_FourFlames_Flame_A");
    CKGroup *allLevel = BML::Engine::TryFind<CKGroup>(ctx, "All_Level");
    auto *engine = BML::Engine::BorrowContext(ctx).Value();
    CKScene *scene = engine->GetCurrentScene();

    int counter = 0;
    auto createFlame = [&counter, flame, engine, &dep, allLevel, scene]() {
        std::string suffix = "_Dual_" + std::to_string(counter++);
        auto *newFlame =
            static_cast<CK3dEntity *>(engine->CopyObject(flame, &dep, suffix.data()));
        scene->Activate(newFlame, false);
        allLevel->AddObject(newFlame);
        for (int i = 0; i < newFlame->GetScriptCount(); i++)
            scene->Activate(newFlame->GetScript(i), true);
        return newFlame;
    };

    VxVector vec(7.3338f, 2.0526f, 6.1448f);
    createFlame()->SetPosition(&vec, m_DualFlames[0]);
    vec.Set(-7.2214f, 2.0526f, 6.1448f);
    createFlame()->SetPosition(&vec, m_DualFlames[0]);
    vec.Set(-7.2214f, 2.0526f, -6.1318f);
    createFlame()->SetPosition(&vec, m_DualFlames[0]);
    vec.Set(7.3338f, 2.0526f, -6.1318f);
    createFlame()->SetPosition(&vec, m_DualFlames[0]);

    VxVector vec1(0.0400f, 2.0526f, -6.9423f);
    VxVector vec2(0.0392f, 2.0526f, 7.0605f);
    for (auto i = 1u; i < m_DualFlames.size(); i++) {
        createFlame()->SetPosition(&vec1, m_DualFlames[i]);
        createFlame()->SetPosition(&vec2, m_DualFlames[i]);
    }
}
