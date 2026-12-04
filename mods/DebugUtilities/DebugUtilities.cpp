#include "DebugUtilities.h"
#include "DebugCommands.h"

#include <BML/Behavior/Blocks/ObjectLoad.hpp>
#include <BML/Behavior/Blocks/Physicalize.hpp>
#include <BML/Guids.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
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

BML::Behavior::Blocks::Physicalize::Options
PhysicsOptions(CK3dEntity *target, bool fixed, float friction, float elasticity, float mass,
               const char *group, bool frozen, bool collision, bool massCenter, float linear,
               float rotational, const char *surface, VxVector center) {
    BML::Behavior::Blocks::Physicalize::Options o;
    o.Target = target;
    o.Fixed = fixed;
    o.Friction = friction;
    o.Elasticity = elasticity;
    o.Mass = mass;
    o.CollisionGroup = group ? group : "";
    o.StartFrozen = frozen;
    o.EnableCollision = collision;
    o.CalculateMassCenter = massCenter;
    o.LinearDamping = linear;
    o.RotationalDamping = rotational;
    o.CollisionSurface = surface ? surface : "";
    o.MassCenter = center;
    return o;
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

bool Unphysicalize(BML::Behavior::Session &s, const BML::Context &c, CK3dEntity *o) {
    return o && RunPhysics(s, c,
        PhysicsOptions(o, false, .7f, .4f, 1, "", false, true, false, .1f, .1f, "", {}), 1);
}

void PhysicalizeBall(BML::Behavior::Session &s, const BML::Context &c, CK3dEntity *target,
                     bool fixed, float friction, float elasticity, float mass, const char *group,
                     bool frozen, bool collision, bool massCenter, float linear, float rotational,
                     const char *surface) {
    auto o = PhysicsOptions(target, fixed, friction, elasticity, mass, group, frozen, collision,
                            massCenter, linear, rotational, surface, {});
    o.Geometry = BML::Behavior::Blocks::Physicalize::Shape::Ball;
    o.Center = VxVector(0, 0, 0);
    o.Radius = 2.0f;
    RunPhysics(s, c, std::move(o));
}

void PhysicalizeConvex(BML::Behavior::Session &s, const BML::Context &c, CK3dEntity *target,
                       bool fixed, float friction, float elasticity, float mass, const char *group,
                       bool frozen, bool collision, bool massCenter, float linear,
                       float rotational, const char *surface, VxVector center, CKMesh *mesh) {
    auto o = PhysicsOptions(target, fixed, friction, elasticity, mass, group, frozen, collision,
                            massCenter, linear, rotational, surface, center);
    o.Mesh = mesh;
    RunPhysics(s, c, std::move(o));
}

CKObject *LoadObject(BML::Behavior::Session &s, const BML::Context &c, const char *file,
                     bool rename, const char *master) {
    if (!s)
        s = BML::Behavior::Session::Open(c).Value();
    BML::Behavior::Blocks::ObjectLoad::Options options;
    options.File = file;
    std::replace(options.File.begin(), options.File.end(), '\\', '/');
    options.MasterName = master ? master : "";
    auto block = BML::Behavior::Blocks::ObjectLoad::Make(s, options);
    if (!block)
        throw std::runtime_error("Object Load definition: " + block.GetStatus().Message);
    auto call =
        block.Value().Call(BML::Behavior::Selector::At(0), BML::Behavior::Signals().Pouts());
    if (!call)
        throw std::runtime_error("Object Load call: " + call.GetStatus().Message);
    auto frames = call.Value().TakeFrames();
    if (!frames)
        throw std::runtime_error("Object Load frames: " + frames.GetStatus().Message);
    if (frames.Value().Size() == 0)
        return nullptr;
    auto frame = frames.Value()[frames.Value().Size() - 1];
    auto ref = frame.Pout<BML_ObjectRef>(BML::Behavior::Selector::At(1));
    auto *o = BML::Engine::BorrowObject<CKObject>(c, ref.Value()).Value();
    if (rename) {
        static uint64_t loadCount = 0;
        const auto suffix = "_BMLLoad_" + std::to_string(++loadCount);
        auto objects = frame.Pout<BML::Behavior::ObjectList>(BML::Behavior::Selector::At(0)).Value();
        for (const auto object : objects) {
            auto borrowed = BML::Engine::BorrowObject<CKBeObject>(c, object);
            if (!borrowed)
                continue;
            auto *item = borrowed.Value();
            std::string name = item->GetName() ? item->GetName() : "";
            name += suffix;
            item->SetName(const_cast<CKSTRING>(name.c_str()));
        }
    }
    return o;
}
} // namespace

BML_DEFINE_MOD(DebugUtilities, {
    .Id = "DebugUtilities",
    .Name = "Debug Utilities",
    .Version = "0.3.2",
    .Author = "Gamepiaynmo & Kakuty",
    .Description = "Ballance Debug Utilities.",
    .MinimumLoaderVersion = BML_VERSION,
})

void DebugUtilities::InitConfig(const BML::Context &ctx) {
    auto cfg = ctx.Config();
    (void)cfg.SetCategoryComment("Debug", "Debug Utilities");

    m_EnableSuicideKey = cfg.Bool("Debug", "EnableSuicideKey", true, "Enable the Suicide Hotkey");
    m_Suicide = cfg.Key("Debug", "Suicide", BML::Key::R, "Suicide");
    m_BallCheat[0] = cfg.Key("Debug", "BallUp", BML::Key::F1, "Apply an upward force to the ball");
    m_BallCheat[1] =
        cfg.Key("Debug", "BallDown", BML::Key::F2, "Apply a downward force to the ball");
    m_ChangeBall[0] = cfg.Key("Debug", "TurnPaper", BML::Key::I, "Turn into paper ball");
    m_ChangeBall[1] = cfg.Key("Debug", "TurnWood", BML::Key::O, "Turn into wood ball");
    m_ChangeBall[2] = cfg.Key("Debug", "TurnStone", BML::Key::P, "Turn into stone ball");
    m_ResetBall = cfg.Key("Debug", "ResetBall", BML::Key::Back, "Reset ball and all moduls");
    m_AddLife = cfg.Key("Debug", "AddLife", BML::Key::L, "Add one extra Life");
    m_SpeedupBall =
        cfg.Key("Debug", "BallSpeedUp", BML::Key::LControl, "Change to 3 times ball speed");
    m_SpeedNotification = cfg.Bool("Debug", "SpeedNotification", true,
                                   "Notify the player when speed of the ball changes.");
    m_SkipRenderKey = cfg.Key("Debug", "SkipRender", BML::Key::F,
                              "Skip rendering of current frames while holding.");

    (void)cfg.SetCategoryComment("Auxiliaries", "Temporal Auxiliary Moduls");
    m_AddBall[0] = cfg.Key("Auxiliaries", "PaperBall", BML::Key::J, "Add a Paper Ball");
    m_AddBall[1] = cfg.Key("Auxiliaries", "WoodBall", BML::Key::K, "Add a Wood Ball");
    m_AddBall[2] = cfg.Key("Auxiliaries", "StoneBall", BML::Key::N, "Add a Stone Ball");
    m_AddBall[3] = cfg.Key("Auxiliaries", "Box", BML::Key::M, "Add a Box");
    m_MoveKeys[0] = cfg.Key("Auxiliaries", "MoveFront", BML::Key::Up, "Move Front");
    m_MoveKeys[1] = cfg.Key("Auxiliaries", "MoveBack", BML::Key::Down, "Move Back");
    m_MoveKeys[2] = cfg.Key("Auxiliaries", "MoveLeft", BML::Key::Left, "Move Left");
    m_MoveKeys[3] = cfg.Key("Auxiliaries", "MoveRight", BML::Key::Right, "Move Right");
    m_MoveKeys[4] = cfg.Key("Auxiliaries", "MoveUp", BML::Key::RShift, "Move Up");
    m_MoveKeys[5] = cfg.Key("Auxiliaries", "MoveDown", BML::Key::RControl, "Move Down");
}

void DebugUtilities::OnLoad(const BML::Context &ctx) {
    InitConfig(ctx);

    m_Balls[0] = ToRef(ctx, static_cast<CK3dEntity *>(LoadObject(
                                m_Behaviors, ctx, "3D Entities\\PH\\P_Ball_Paper.nmo", true,
                                "P_Ball_Paper_MF")));
    m_Balls[1] = ToRef(ctx, static_cast<CK3dEntity *>(LoadObject(
                                m_Behaviors, ctx, "3D Entities\\PH\\P_Ball_Wood.nmo", true,
                                "P_Ball_Wood_MF")));
    m_Balls[2] = ToRef(ctx, static_cast<CK3dEntity *>(LoadObject(
                                m_Behaviors, ctx, "3D Entities\\PH\\P_Ball_Stone.nmo", true,
                                "P_Ball_Stone_MF")));
    m_Balls[3] = ToRef(ctx, static_cast<CK3dEntity *>(LoadObject(
                                m_Behaviors, ctx, "3D Entities\\PH\\P_Box.nmo", true, "P_Box_MF")));

    DebugCommands::Register(ctx, *this);

    auto events = ctx.Events();
    (void)events.OnConfigChanged(
        [this](const BML::Context &c, const BML::Mod::ConfigEvent &event) {
            if (event.Category != "Debug" || !c.Gameplay().CheatEnabled().ValueOr(false))
                return;
            if (event.Key == "BallUp")
                UpdateBallForceKey(c, 0, true);
            else if (event.Key == "BallDown")
                UpdateBallForceKey(c, 1, true);
        });

    (void)events.OnLoadObject(
        [this](const BML::Context &c, const BML::Mod::LoadObjectEvent &event) {
            if (ResourceIs(event.Filename, "3D Entities\\Camera.nmo")) {
                m_CamOrientRef = BML::Engine::FindRef<CK3dEntity>(c, "Cam_OrientRef").ValueOr({});
                m_CamTarget = BML::Engine::FindRef<CK3dEntity>(c, "Cam_Target").ValueOr({});
            }
        });

    (void)events.OnLoadScript(
        [this](const BML::Context &c, const BML::Mod::LoadScriptEvent &event) {
            auto borrowed = BML::Engine::BorrowObject<CKBehavior>(c, event.Script);
            if (!borrowed)
                return;
            auto *script = borrowed.Value();
            if (!script->GetName())
                return;
            if (!std::strcmp(script->GetName(), "Gameplay_Ingame"))
                OnEditScript_Gameplay_Ingame(c, script);
            if (!std::strcmp(script->GetName(), "Gameplay_Events"))
                OnEditScript_Gameplay_Events(c, script);
        });

    (void)events.OnCheatChanged(
        [this](const BML::Context &c, const BML::Mod::CheatEvent &event) {
            if (!event.Enabled && std::abs(m_SpeedTimes - 1.0f) > EPSILON)
                ChangeBallSpeed(c, 1.0f);
            UpdateBallForceKey(c, 0, event.Enabled);
            UpdateBallForceKey(c, 1, event.Enabled);
        });

    (void)events.OnStartLevel([this] {
        m_InLevel = true;
        m_Paused = false;
    });
    (void)events.OnPreResetLevel([this] { m_InLevel = false; });
    (void)events.OnPostResetLevel([this](const BML::Context &c) {
        CKDataArray *ph = BML::Engine::TryFind<CKDataArray>(c, "PH");
        CKContext *engine = BML::Engine::BorrowContext(c).Value();
        for (auto iter = m_TempBalls.rbegin(); iter != m_TempBalls.rend(); iter++) {
            if (ph)
                ph->RemoveRow(iter->first);
            engine->DestroyObject(iter->second);
        }
        m_TempBalls.clear();
    });
    (void)events.OnPauseLevel([this] { m_Paused = true; });
    (void)events.OnUnpauseLevel([this] { m_Paused = false; });
    auto leaveLevel = [this] { m_InLevel = false; };
    (void)events.OnPostExitLevel(leaveLevel);
    (void)events.OnPostNextLevel(leaveLevel);
    (void)events.OnDead(leaveLevel);
    (void)events.OnPostEndLevel(leaveLevel);
    (void)events.OnLevelFinish(leaveLevel);
}

void DebugUtilities::OnProcess(const BML::Context &ctx) {
    auto engine = BML::Engine::BorrowContext(ctx);
    if (!engine)
        return;
    if (auto *tm = engine.Value()->GetTimeManager())
        m_DeltaTime = tm->GetLastDeltaTime() / 10;

    OnProcess_SkipRender(ctx);

    if (ctx.Gameplay().IsPlaying()) {
        OnProcess_Suicide(ctx);

        if (ctx.Gameplay().CheatEnabled().ValueOr(false)) {
            OnProcess_ChangeBall(ctx);
            OnProcess_ResetBall(ctx);
            OnProcess_ChangeSpeed(ctx);
            OnProcess_AddLife(ctx);
            OnProcess_Summon(ctx);
        }
    }
}

bool DebugUtilities::EnsureSession(const BML::Context &ctx) {
    if (m_Behaviors)
        return true;
    auto opened = BML::Behavior::Session::Open(ctx);
    if (!opened) {
        ctx.Log().Warn("Failed to open Behavior session for DebugUtilities: " +
                       opened.GetStatus().Message);
        return false;
    }
    m_Behaviors = std::move(opened).Value();
    return true;
}

void DebugUtilities::UpdateBallForceKey(const BML::Context &, int index, bool enabled) {
    if (!m_BallNavEdit || index < 0 || index >= 2)
        return;
    const uint32_t key =
        enabled ? static_cast<uint32_t>(m_BallCheat[index].Get()) : 0u;
    (void)m_BallNavEdit.SetInput(m_BallForcePort[index], BML::Behavior::Value::Key(key));
}

bool DebugUtilities::KillBall(const BML::Context &ctx) {
    if (!EnsureSession(ctx))
        return false;
    if (!m_DeactivateBall) {
        if (CKBehavior *ingame = BML::Engine::TryFind<CKBehavior>(ctx, "Gameplay_Ingame")) {
            if (auto graph = m_Behaviors.Inspect(ingame)) {
                if (auto ballMgr = graph->FindFirst("BallManager")) {
                    if (auto bmGraph = graph->Inspect(*ballMgr)) {
                        if (auto deact = bmGraph->FindFirst("Deactivate Ball"))
                            m_DeactivateBall = deact->Live();
                    }
                }
            }
        }
    }
    return m_DeactivateBall && static_cast<bool>(m_DeactivateBall.ActivateInput(m_Behaviors, 0));
}

void DebugUtilities::ChangeBallSpeed(const BML::Context &ctx, float times) {
    if (times < 0.1f) {
        ctx.HUD().ShowMessage("Invalid Ball Speed Change");
        return;
    }

    if (!ctx.Gameplay().IsIngame())
        return;

    bool notify = true;
    CKDataArray *physicsBall = BML::Engine::Borrow(ctx, m_PhysicsBall).ValueOr(nullptr);
    CKDataArray *curLevel = BML::Engine::Borrow(ctx, m_CurLevel).ValueOr(nullptr);

    if (!physicsBall) {
        physicsBall = BML::Engine::TryFind<CKDataArray>(ctx, "Physicalize_GameBall");
        m_PhysicsBall = ToRef(ctx, physicsBall);
        if (physicsBall) {
            for (int i = 0; i < physicsBall->GetRowCount(); i++) {
                const char *ballName = StringCell(*physicsBall, i, 0);
                if (!ballName || !*ballName)
                    continue;
                float force = 0.0f;
                physicsBall->GetElementValue(i, 7, &force);
                m_Forces[ballName] = force;
            }
        }
    }
    auto rebindForce = [&]() -> bool {
        m_Force.Reset();
        if (!EnsureSession(ctx))
            return false;
        CKBehavior *ingame = BML::Engine::TryFind<CKBehavior>(ctx, "Gameplay_Ingame");
        if (!ingame)
            return false;
        auto graph = m_Behaviors.Inspect(ingame);
        if (!graph)
            return false;
        auto ballNav = graph->FindFirst("Ball Navigation");
        if (!ballNav)
            return false;
        m_Force = ballNav->Pin(0).Live(BML::Behavior::SlotSource::Real);
        return static_cast<bool>(m_Force);
    };
    if (!m_Force)
        (void)rebindForce();

    if (physicsBall && EnsureSession(ctx) && m_Force && curLevel) {
        CKObject *curBall = curLevel->GetElementObject(0, 1);
        if (curBall && curBall->GetName()) {
            auto iter = m_Forces.find(curBall->GetName());
            if (iter != m_Forces.end()) {
                float force = iter->second * times;
                auto current = m_Force.ReadAs<float>(m_Behaviors);
                if (!current &&
                    current.GetStatus().Error == BML::Behavior::Error::LayoutChanged &&
                    rebindForce()) {
                    current = m_Force.ReadAs<float>(m_Behaviors);
                }
                if (current && force == current.Value())
                    notify = false;
                auto written = m_Force.Write(m_Behaviors, force);
                if (!written &&
                    written.GetStatus().Error == BML::Behavior::Error::LayoutChanged &&
                    rebindForce()) {
                    (void)m_Force.Write(m_Behaviors, force);
                }
            }
        }

        for (int i = 0; i < physicsBall->GetRowCount(); i++) {
            const char *ballName = StringCell(*physicsBall, i, 0);
            if (!ballName || !*ballName)
                continue;
            auto iter = m_Forces.find(ballName);
            if (iter != m_Forces.end()) {
                float force = iter->second * times;
                physicsBall->SetElementValue(i, 7, &force);
            }
        }

        if (notify && m_SpeedNotification.Get()) {
            char msg[96];
            std::snprintf(msg, sizeof(msg), "Current Ball Speed Changed to %g times", times);
            ctx.HUD().ShowMessage(msg);
        }

        m_SpeedTimes = times;
    }
}

void DebugUtilities::ResetBall(const BML::Context &ctx) {
    CKMessageManager *mm = BML::Engine::BorrowContext(ctx).Value()->GetMessageManager();
    CKMessageType ballDeactivate = mm->AddMessageType("BallNav deactivate");

    mm->SendMessageSingle(ballDeactivate, BML::Engine::TryFind<CKGroup>(ctx, "All_Gameplay"));
    mm->SendMessageSingle(ballDeactivate, BML::Engine::TryFind<CKGroup>(ctx, "All_Sound"));

    (void)ctx.Timers().AfterTicks(2, [this](const BML::Context &c2) {
        auto *curLevel = BML::Engine::Borrow(c2, m_CurLevel).ValueOr(nullptr);
        if (!curLevel || !m_Behaviors || !m_DynamicPos)
            return;
        auto *curBall = static_cast<CK3dEntity *>(curLevel->GetElementObject(0, 1));
        if (!curBall)
            return;
        Unphysicalize(m_Behaviors, c2, curBall);

        (void)m_DynamicPos.ActivateInput(m_Behaviors, 1);

        (void)c2.Timers().AfterTicks(
            1, [this, curBallRef = ToRef(c2, curBall)](const BML::Context &c3) {
                auto *cBall = BML::Engine::Borrow(c3, curBallRef).ValueOr(nullptr);
                auto *cLevel = BML::Engine::Borrow(c3, m_CurLevel).ValueOr(nullptr);
                if (!cBall || !cLevel)
                    return;
                VxMatrix matrix;
                cLevel->GetElementValue(0, 3, &matrix);
                cBall->SetWorldMatrix(matrix);

                if (CK3dEntity *camMF = BML::Engine::TryFind<CK3dEntity>(c3, "Cam_MF")) {
                    (void)BML::Engine::RestoreIC(c3, camMF, true);
                    camMF->SetWorldMatrix(matrix);
                }

                (void)c3.Timers().AfterTicks(1, [this](const BML::Context &) {
                    if (!m_Behaviors || !m_DynamicPos || !m_PhysicsNewBall)
                        return;
                    (void)m_DynamicPos.ActivateInput(m_Behaviors, 0);
                    (void)m_PhysicsNewBall.ActivateInput(m_Behaviors, 0, true, true);
                });
            });
    });
}

int DebugUtilities::GetSectorCount(const BML::Context &ctx) {
    CKDataArray *checkPoints = BML::Engine::TryFind<CKDataArray>(ctx, "Checkpoints");
    return checkPoints ? checkPoints->GetRowCount() : 0;
}

void DebugUtilities::SetSector(const BML::Context &ctx, int sector) {
    if (!ctx.Gameplay().IsPlaying())
        return;

    CKDataArray *checkPoints = BML::Engine::TryFind<CKDataArray>(ctx, "Checkpoints");
    CKDataArray *resetPoints = BML::Engine::TryFind<CKDataArray>(ctx, "ResetPoints");
    auto *curLevel = BML::Engine::Borrow(ctx, m_CurLevel).ValueOr(nullptr);
    auto *ingameParam = BML::Engine::Borrow(ctx, m_IngameParam).ValueOr(nullptr);
    if (!checkPoints || !resetPoints || !EnsureSession(ctx) || !m_CurSector || !curLevel ||
        !ingameParam)
        return;

    if (sector < 1 || sector > checkPoints->GetRowCount() + 1)
        return;

    auto curSectorRead = m_CurSector.ReadAs<std::int32_t>(m_Behaviors);
    if (!curSectorRead)
        return;
    int curSector = curSectorRead.Value();
    if (curSector == sector)
        return;

    VxMatrix matrix;
    resetPoints->GetElementValue(sector - 1, 0, &matrix);
    curLevel->SetElementValue(0, 3, &matrix);

    ingameParam->SetElementValue(0, 1, &sector);
    ingameParam->SetElementValue(0, 2, &curSector);
    (void)m_CurSector.Write(m_Behaviors, static_cast<std::int32_t>(sector));

    ctx.HUD().ShowMessage("Changed to Sector " + std::to_string(sector));

    BML::Behavior::LiveNode sectorMgr;
    if (auto mgrRef = BML::Engine::FindRef<CKBehavior>(ctx, "Gameplay_SectorManager")) {
        sectorMgr = BML::Behavior::LiveNode::FromScript(mgrRef.Value().Raw());
        (void)sectorMgr.ActivateSceneReset(m_Behaviors);
    }

    (void)ctx.Timers().EveryTicks(
        1, [this, sector, cpRef = ToRef(ctx, checkPoints),
            sectorMgr](const BML::Context &tc) {
            if (m_Behaviors && sectorMgr && sectorMgr.IsActive(m_Behaviors).ValueOr(false))
                return true;

            (void)tc.Timers().AfterTicks(2, [this, cpRef, sector](const BML::Context &tc2) {
                auto *cLevel = BML::Engine::Borrow(tc2, m_CurLevel).ValueOr(nullptr);
                auto *cCheckpoints = BML::Engine::Borrow(tc2, cpRef).ValueOr(nullptr);
                auto *eng = BML::Engine::BorrowContext(tc2).Value();
                if (!cLevel || !cCheckpoints)
                    return;

                CKBOOL active = false;
                cLevel->SetElementValue(0, 4, &active);

                CK_ID flameId = 0;
                cCheckpoints->GetElementValue(sector % 2, 1, &flameId);
                auto *flame = static_cast<CK3dEntity *>(eng->GetObject(flameId));
                eng->GetCurrentScene()->Activate(flame->GetScript(0), true);

                cCheckpoints->GetElementValue(sector - 1, 1, &flameId);
                flame = static_cast<CK3dEntity *>(eng->GetObject(flameId));
                eng->GetCurrentScene()->Activate(flame->GetScript(0), true);

                if (sector > cCheckpoints->GetRowCount()) {
                    CKMessageManager *mm = eng->GetMessageManager();
                    CKMessageType msg = mm->AddMessageType("last Checkpoint reached");
                    mm->SendMessageSingle(msg, BML::Engine::TryFind<CKGroup>(tc2, "All_Sound"));
                    ResetBall(tc2);
                } else {
                    (void)tc2.Timers().AfterTicks(
                        2, [this, sector, cpRef,
                            flameRef = ToRef(tc2, flame)](const BML::Context &tc3) {
                            auto *f = BML::Engine::Borrow(tc3, flameRef).ValueOr(nullptr);
                            auto *cLevel3 = BML::Engine::Borrow(tc3, m_CurLevel).ValueOr(nullptr);
                            auto *cCheckpoints3 =
                                BML::Engine::Borrow(tc3, cpRef).ValueOr(nullptr);
                            auto *eng3 = BML::Engine::BorrowContext(tc3).Value();
                            if (!f || !cLevel3 || !cCheckpoints3)
                                return;
                            VxMatrix mat;
                            cCheckpoints3->GetElementValue(sector - 1, 0, &mat);
                            f->SetWorldMatrix(mat);
                            CKBOOL active3 = true;
                            cLevel3->SetElementValue(0, 4, &active3);
                            eng3->GetCurrentScene()->Activate(f->GetScript(0), true);
                            (void)BML::Engine::Show(tc3, f, BML::ShowOption::Show, true);

                            ResetBall(tc3);
                        });
                }
            });
            return false;
        });
}

void DebugUtilities::OnEditScript_Gameplay_Ingame(const BML::Context &ctx, CKBehavior *script) {
    ctx.Log().Info("Debug Ball Force");
    m_BallNavEdit = {};
    m_BallForcePort[0] = {};
    m_BallForcePort[1] = {};
    m_Force.Reset();
    m_DynamicPos.Reset();
    m_PhysicsNewBall.Reset();
    m_DeactivateBall.Reset();
    m_SetNewBall.Reset();
    m_CurTrafo.Reset();

    if (!script || !EnsureSession(ctx))
        return;

    auto ingameGraph = m_Behaviors.Inspect(script);
    if (!ingameGraph) {
        ctx.Log().Warn("Failed to inspect Gameplay_Ingame for DebugUtilities: " +
                       ingameGraph.GetStatus().Message);
        return;
    }

    if (auto ballNavNode = ingameGraph->FindFirst("Ball Navigation")) {
        m_Force = ballNavNode->Pin(0).Live(BML::Behavior::SlotSource::Real);
        if (auto ballNavGraph = ingameGraph->Inspect(*ballNavNode)) {
            auto nop0Node = ballNavGraph->FindNth("Nop", 0);
            auto nop1Node = ballNavGraph->FindNth("Nop", 1);
            auto opNode = ballNavGraph->FindFirst("Op");
            auto spfNode = ballNavGraph->FindFirst("SetPhysicsForce");
            auto wakeNode = ballNavGraph->FindFirst("Physics WakeUp");
            if (nop0Node && nop1Node && opNode && spfNode && wakeNode) {
                BML::Behavior::Edit edit;
                auto root = edit.Root();
                BML::Behavior::Edit::Node nop[2] = {root.Use(*nop0Node), root.Use(*nop1Node)};
                auto op = root.Use(*opNode);
                auto spf = root.Use(*spfNode);
                auto wake = root.Use(*wakeNode);

                BML::Behavior::Edit::Port keyPorts[2] = {
                    root.AppendLocal("Up", CKPGUID_KEY),
                    root.AppendLocal("Down", CKPGUID_KEY),
                };
                root.Bind(keyPorts[0], BML::Behavior::Value::Key(0u));
                root.Bind(keyPorts[1], BML::Behavior::Value::Key(0u));

                BML::Behavior::Edit::Port dirPorts[2] = {
                    root.AppendLocal("Up", CKPGUID_VECTOR),
                    root.AppendLocal("Down", CKPGUID_VECTOR),
                };
                root.Bind(dirPorts[0], VxVector(0, 1, 0));
                root.Bind(dirPorts[1], VxVector(0, -1, 0));

                const auto keyEventBlock = m_Behaviors.Use(VT_CONTROLLERS_KEYEVENT);
                const auto forceBlock = m_Behaviors.Use(PHYSICS_RT_PHYSICSFORCE);
                for (int i = 0; i < 2; ++i) {
                    auto keyevent = root.Add(keyEventBlock);
                    auto phyforce = root.Add(forceBlock);
                    root.Bind(keyevent.Pin(0), keyPorts[i]);
                    root.Flow(nop[0].Out(0), keyevent.In(0));
                    root.Flow(nop[1].Out(0), keyevent.In(1));

                    root.Share(phyforce.Target(), spf.Target());
                    root.Share(phyforce.Pin(0), spf.Pin(0));
                    root.Share(phyforce.Pin(1), spf.Pin(1));
                    root.Bind(phyforce.Pin(2), dirPorts[i]);
                    root.Share(phyforce.Pin(3), spf.Pin(3));
                    root.Share(phyforce.Pin(4), op.Pin(0));

                    root.Flow(keyevent.Out(0), phyforce.In(0));
                    root.Flow(keyevent.Out(1), phyforce.In(1));
                    root.Flow(nop[1].Out(0), phyforce.In(1));
                    root.Flow(phyforce.Out(0), wake.In(0));
                    root.Flow(phyforce.Out(1), wake.In(0));
                }

                auto submitted = m_Behaviors.Apply(
                    "DebugUtilities.BallNav",
                    BML::Behavior::EditOwnership::Submission,
                    BML::Behavior::On(*ballNavGraph, edit));
                if (submitted) {
                    m_BallNavEdit = std::move(submitted).Value();
                    m_BallForcePort[0] = keyPorts[0];
                    m_BallForcePort[1] = keyPorts[1];
                    const bool cheatEnabled = ctx.Gameplay().CheatEnabled().ValueOr(false);
                    UpdateBallForceKey(ctx, 0, cheatEnabled);
                    UpdateBallForceKey(ctx, 1, cheatEnabled);
                    // Appending Up/Down locals bumps Ball Navigation's LayoutGeneration,
                    // so refresh m_Force against the post-edit layout.
                    if (auto refreshed = m_Behaviors.Inspect(script)) {
                        if (auto refreshedNav = refreshed->FindFirst("Ball Navigation"))
                            m_Force = refreshedNav->Pin(0).Live(BML::Behavior::SlotSource::Real);
                    }
                } else {
                    ctx.Log().Warn("Failed to apply DebugUtilities Ball Navigation edit: " +
                                   submitted.GetStatus().Message);
                }
            }
        }
    }

    if (auto ballMgr = ingameGraph->FindFirst("BallManager")) {
        if (auto dyn = ingameGraph->FindNext(*ballMgr, "TT Set Dynamic Position"))
            m_DynamicPos = dyn->Live();
        if (auto bmGraph = ingameGraph->Inspect(*ballMgr)) {
            if (auto newBall = bmGraph->FindFirst("New Ball")) {
                if (auto nbGraph = bmGraph->Inspect(*newBall)) {
                    if (auto phy = nbGraph->FindFirst("physicalize new Ball"))
                        m_PhysicsNewBall = phy->Live();
                }
            }
            if (auto deact = bmGraph->FindFirst("Deactivate Ball"))
                m_DeactivateBall = deact->Live();
        }
    }

    if (auto trafoMgr = ingameGraph->FindFirst("Trafo Manager")) {
        if (auto tmGraph = ingameGraph->Inspect(*trafoMgr)) {
            if (auto setNewBall = tmGraph->FindFirst("set new Ball")) {
                m_SetNewBall = setNewBall->Live();
                if (auto snbGraph = tmGraph->Inspect(*setNewBall)) {
                    if (auto sop = snbGraph->FindFirst("Switch On Parameter"))
                        m_CurTrafo = sop->Pin(0).Live(BML::Behavior::SlotSource::Direct);
                }
            }
        }
    }
    m_CurLevel = BML::Engine::FindRef<CKDataArray>(ctx, "CurrentLevel").ValueOr({});
    m_IngameParam = BML::Engine::FindRef<CKDataArray>(ctx, "IngameParameter").ValueOr({});
}

void DebugUtilities::OnEditScript_Gameplay_Events(const BML::Context &ctx, CKBehavior *script) {
    m_CurSector.Reset();
    if (!script || !EnsureSession(ctx))
        return;
    auto graph = m_Behaviors.Inspect(script);
    if (!graph)
        return;
    if (auto next = graph->FindNext(graph->Root().In(0)))
        m_CurSector = next->Pout(0).Destination(0);
}

void DebugUtilities::OnProcess_Suicide(const BML::Context &ctx) {
    if (m_EnableSuicideKey.Get() && !m_SuicideCd && ctx.Input().IsKeyPressed(m_Suicide.Get())) {
        (void)ctx.Commands().Execute("kill");
        m_SuicideCd = true;
        if (auto res = ctx.Timers().After(1000ms, [this]() { m_SuicideCd = false; }); !res) {
            m_SuicideCd = false;
            ctx.Log().Warn(std::string("Failed to schedule suicide cooldown reset: ") +
                           std::string(res.Error().Text()));
        }
    }
}

void DebugUtilities::OnProcess_ChangeBall(const BML::Context &ctx) {
    if (m_ChangeBallCd != 0)
        return;

    static char trafoTypes[3][6] = {"paper", "wood", "stone"};

    for (int i = 0; i < 3; i++) {
        if (!ctx.Input().IsKeyPressed(m_ChangeBall[i].Get()))
            continue;

        auto blockRes = ctx.Input().AcquireBlock(BML::InputMask::Keyboard);
        if (!blockRes) {
            ctx.Log().Warn(std::string("Failed to acquire keyboard block for ball change: ") +
                           std::string(blockRes.Error().Text()));
            break;
        }
        m_ChangeBallBlock = std::move(blockRes).Value();
        m_ChangeBallCd = 2;

        auto *level = BML::Engine::Borrow(ctx, m_CurLevel).ValueOr(nullptr);
        auto *ball = level ? CK3dEntity::Cast(level->GetElementObject(0, 1)) : nullptr;
        const auto ballRef = ToRef(ctx, ball);
        const auto levelRef = m_CurLevel;
        auto timerRes = ctx.Timers().After(10us,
            [this, i, levelRef, ballRef, trafo = m_CurTrafo,
             setBall = m_SetNewBall, physics = m_PhysicsNewBall](const BML::Context &c) {
            (void)m_ChangeBallBlock.Release();
            m_ChangeBallCd = 0;
            auto *curLevel = BML::Engine::Borrow(c, levelRef).ValueOr(nullptr);
            auto *curBall = BML::Engine::Borrow(c, ballRef).ValueOr(nullptr);
            if (m_CurLevel != levelRef || !curLevel || !curBall ||
                curLevel->GetElementObject(0, 1) != curBall ||
                !m_Behaviors || !trafo || !setBall || !physics)
                return;
            const auto physicsState = physics.ReadState(
                m_Behaviors, BML::Behavior::SlotKind::In, 0);
            const auto previous = trafo.ReadAs<std::string>(m_Behaviors);
            if (!physicsState || !previous || !trafo.Write(m_Behaviors, trafoTypes[i])) {
                c.Log().Warn("Could not prepare the ball transformation.");
                return;
            }
            const bool released = Unphysicalize(m_Behaviors, c, curBall);
            if (!released || !setBall.ActivateInput(m_Behaviors, 0)) {
                const auto restored = trafo.Write(m_Behaviors, previous.Value());
                const auto physicalized = physics.ActivateInput(m_Behaviors, 0, true, true);
                if (!restored || !physicalized)
                    c.Log().Warn("Could not fully restore the original ball after the transformation failed.");
                else
                    c.Log().Warn("Could not activate the ball transformation.");
                return;
            }

            if (auto engine = BML::Engine::BorrowContext(c); engine && engine.Value()) {
                if (CKMessageManager *mm = engine.Value()->GetMessageManager()) {
                    const CKMessageType ballDeactivate = mm->AddMessageType("BallNav deactivate");
                    mm->SendMessageSingle(ballDeactivate,
                                          BML::Engine::TryFind<CKGroup>(c, "All_Gameplay"));
                    mm->SendMessageSingle(ballDeactivate,
                                          BML::Engine::TryFind<CKGroup>(c, "All_Sound"));
                }
            }
            c.Log().Info(i == 0   ? "Set to Paper Ball"
                         : i == 1 ? "Set to Wood Ball"
                                  : "Set to Stone Ball");
        });
        if (!timerRes) {
            (void)m_ChangeBallBlock.Release();
            m_ChangeBallCd = 0;
            ctx.Log().Warn(std::string("Failed to schedule ball change timer: ") +
                           std::string(timerRes.Error().Text()));
            break;
        }

        break;
    }
}

void DebugUtilities::OnProcess_ResetBall(const BML::Context &ctx) {
    if (!ctx.Input().IsKeyPressed(m_ResetBall.Get()))
        return;

    CKMessageManager *mm = BML::Engine::BorrowContext(ctx).Value()->GetMessageManager();
    CKMessageType ballDeactivate = mm->AddMessageType("BallNav deactivate");

    mm->SendMessageSingle(ballDeactivate, BML::Engine::TryFind<CKGroup>(ctx, "All_Gameplay"));
    mm->SendMessageSingle(ballDeactivate, BML::Engine::TryFind<CKGroup>(ctx, "All_Sound"));

    (void)ctx.Timers().AfterTicks(2, [this](const BML::Context &c2) {
        auto *curLevel = BML::Engine::Borrow(c2, m_CurLevel).ValueOr(nullptr);
        auto *ingameParam = BML::Engine::Borrow(c2, m_IngameParam).ValueOr(nullptr);
        if (!curLevel || !ingameParam || !EnsureSession(c2) || !m_CurSector)
            return;
        auto *curBall = static_cast<CK3dEntity *>(curLevel->GetElementObject(0, 1));
        if (!curBall)
            return;

        Unphysicalize(m_Behaviors, c2, curBall);

        if (CKDataArray *ph = BML::Engine::TryFind<CKDataArray>(c2, "PH")) {
            for (int i = 0; i < ph->GetRowCount(); i++) {
                CKBOOL set = true;
                const char *name = StringCell(*ph, i, 1);
                if (name && std::string_view(name) == "P_Extra_Point")
                    ph->SetElementValue(i, 4, &set);
            }
        }

        auto sectorRead = m_CurSector.ReadAs<std::int32_t>(m_Behaviors);
        if (!sectorRead)
            return;
        int sectorVal = sectorRead.Value();
        ingameParam->SetElementValue(0, 1, &sectorVal);
        ingameParam->SetElementValue(0, 2, &sectorVal);

        BML::Behavior::LiveNode sectorMgr;
        if (auto mgrRef = BML::Engine::FindRef<CKBehavior>(c2, "Gameplay_SectorManager")) {
            sectorMgr = BML::Behavior::LiveNode::FromScript(mgrRef.Value().Raw());
            (void)sectorMgr.ActivateSceneReset(m_Behaviors);
        }

        (void)c2.Timers().EveryTicks(
            1, [this, curBallRef = ToRef(c2, curBall), sectorMgr](const BML::Context &c3) {
                if (m_Behaviors && sectorMgr && sectorMgr.IsActive(m_Behaviors).ValueOr(false))
                    return true;

                if (m_Behaviors && m_DynamicPos)
                    (void)m_DynamicPos.ActivateInput(m_Behaviors, 1);

                (void)c3.Timers().AfterTicks(1, [this, curBallRef](const BML::Context &c4) {
                    auto *cBall = BML::Engine::Borrow(c4, curBallRef).ValueOr(nullptr);
                    auto *cLevel = BML::Engine::Borrow(c4, m_CurLevel).ValueOr(nullptr);
                    if (!cBall || !cLevel)
                        return;
                    VxMatrix matrix;
                    cLevel->GetElementValue(0, 3, &matrix);
                    cBall->SetWorldMatrix(matrix);

                    if (CK3dEntity *camMF = BML::Engine::TryFind<CK3dEntity>(c4, "Cam_MF")) {
                        (void)BML::Engine::RestoreIC(c4, camMF, true);
                        camMF->SetWorldMatrix(matrix);
                    }

                    (void)c4.Timers().AfterTicks(1, [this](const BML::Context &c5) {
                        if (!m_Behaviors || !m_DynamicPos || !m_PhysicsNewBall)
                            return;
                        (void)m_DynamicPos.ActivateInput(m_Behaviors, 0);
                        (void)m_PhysicsNewBall.ActivateInput(m_Behaviors, 0, true, true);
                        c5.Log().Info("Sector Reset");
                    });
                });

                return false;
            });
    });
}

void DebugUtilities::OnProcess_ChangeSpeed(const BML::Context &ctx) {
    bool speedup = ctx.Input().IsKeyDown(m_SpeedupBall.Get());
    if (speedup && !m_Speedup)
        (void)ctx.Commands().Execute("speed 3");
    if (!speedup && m_Speedup)
        (void)ctx.Commands().Execute("speed 1");
    m_Speedup = speedup;
}

void DebugUtilities::OnProcess_AddLife(const BML::Context &ctx) {
    if (!m_AddLifeCd && ctx.Input().IsKeyPressed(m_AddLife.Get())) {
        if (auto engine = BML::Engine::BorrowContext(ctx); engine && engine.Value()) {
            if (CKMessageManager *mm = engine.Value()->GetMessageManager()) {
                CKMessageType addLife = mm->AddMessageType("Life_Up");
                mm->SendMessageSingle(addLife, BML::Engine::TryFind<CKGroup>(ctx, "All_Gameplay"));
                mm->SendMessageSingle(addLife, BML::Engine::TryFind<CKGroup>(ctx, "All_Sound"));
            }
        }
        m_AddLifeCd = true;
        if (auto res = ctx.Timers().After(1000ms, [this]() { m_AddLifeCd = false; }); !res) {
            m_AddLifeCd = false;
            ctx.Log().Warn(std::string("Failed to schedule add-life cooldown reset: ") +
                           std::string(res.Error().Text()));
        }
    }
}

void DebugUtilities::OnProcess_SkipRender(const BML::Context &ctx) {
    auto rc = BML::Engine::BorrowRenderContext(ctx);
    if (!rc)
        return;
    m_SkipRender = (ctx.Gameplay().CheatEnabled().ValueOr(false) &&
                    ctx.Input().IsKeyDown(m_SkipRenderKey.Get()));
    if (m_SkipRender)
        rc.Value()->ChangeCurrentRenderOptions(0, CK_RENDER_DEFAULTSETTINGS);
    else
        rc.Value()->ChangeCurrentRenderOptions(CK_RENDER_DEFAULTSETTINGS, 0);
}

void DebugUtilities::OnProcess_Summon(const BML::Context &ctx) {
    auto input = ctx.Input();
    auto *engine = BML::Engine::BorrowContext(ctx).Value();
    auto *camTarget = BML::Engine::Borrow(ctx, m_CamTarget).ValueOr(nullptr);
    auto *camOrientRef = BML::Engine::Borrow(ctx, m_CamOrientRef).ValueOr(nullptr);
    VxVector vector;

    if (m_CurSel < 0) {
        for (int i = 0; i < 4; i++) {
            if (input.IsKeyDown(m_AddBall[i].Get())) {
                m_CurSel = i;
                if (auto blockRes = input.AcquireBlock(BML::InputMask::All))
                    m_SummonBlock = std::move(blockRes).Value();
                else
                    ctx.Log().Warn(std::string("Failed to acquire summon input block: ") +
                                   std::string(blockRes.Error().Text()));
                break;
            }
        }

        if (m_CurSel >= 0) {
            auto *srcBall = BML::Engine::Borrow(ctx, m_Balls[m_CurSel]).ValueOr(nullptr);
            auto *curObj = static_cast<CK3dEntity *>(engine->CopyObject(srcBall));
            m_CurObj = ToRef(ctx, curObj);
            if (curObj && camTarget) {
                vector = VxVector(0, 5, 0);
                curObj->SetPosition(&vector, camTarget);
                curObj->Show();
            }
        }
    } else if (input.IsKeyDown(m_AddBall[m_CurSel].Get(), BML::Input::ReadFlags::Raw)) {
        auto *curObj = BML::Engine::Borrow(ctx, m_CurObj).ValueOr(nullptr);
        if (!curObj || !camOrientRef)
            return;
        if (input.IsKeyDown(m_MoveKeys[0].Get(), BML::Input::ReadFlags::Raw)) {
            vector = VxVector(0, 0, 0.1f * m_DeltaTime);
            curObj->Translate(&vector, camOrientRef);
        }
        if (input.IsKeyDown(m_MoveKeys[1].Get(), BML::Input::ReadFlags::Raw)) {
            vector = VxVector(0, 0, -0.1f * m_DeltaTime);
            curObj->Translate(&vector, camOrientRef);
        }
        if (input.IsKeyDown(m_MoveKeys[2].Get(), BML::Input::ReadFlags::Raw)) {
            vector = VxVector(-0.1f * m_DeltaTime, 0, 0);
            curObj->Translate(&vector, camOrientRef);
        }
        if (input.IsKeyDown(m_MoveKeys[3].Get(), BML::Input::ReadFlags::Raw)) {
            vector = VxVector(0.1f * m_DeltaTime, 0, 0);
            curObj->Translate(&vector, camOrientRef);
        }
        if (input.IsKeyDown(m_MoveKeys[4].Get(), BML::Input::ReadFlags::Raw)) {
            vector = VxVector(0, 0.1f * m_DeltaTime, 0);
            curObj->Translate(&vector, camOrientRef);
        }
        if (input.IsKeyDown(m_MoveKeys[5].Get(), BML::Input::ReadFlags::Raw)) {
            vector = VxVector(0, -0.1f * m_DeltaTime, 0);
            curObj->Translate(&vector, camOrientRef);
        }
    } else {
        auto *curObj = BML::Engine::Borrow(ctx, m_CurObj).ValueOr(nullptr);
        if (curObj) {
            CKMesh *mesh = curObj->GetMesh(0);
            switch (m_CurSel) {
            case 0:
                PhysicalizeConvex(m_Behaviors, ctx, curObj, false, 0.5f, 0.4f, 0.2f, "", false,
                                  true, false, 1.5f, 0.1f, mesh->GetName(), VxVector(0, 0, 0),
                                  mesh);
                break;
            case 1:
                PhysicalizeBall(m_Behaviors, ctx, curObj, false, 0.6f, 0.2f, 2.0f, "", false, true,
                                false, 0.6f, 0.1f, mesh->GetName());
                break;
            case 2:
                PhysicalizeBall(m_Behaviors, ctx, curObj, false, 0.7f, 0.1f, 10.0f, "", false, true,
                                false, 0.2f, 0.1f, mesh->GetName());
                break;
            default:
                PhysicalizeConvex(m_Behaviors, ctx, curObj, false, 0.7f, 0.3f, 1.0f, "", false,
                                  true, false, 0.1f, 0.1f, mesh->GetName(), VxVector(0, 0, 0),
                                  mesh);
                break;
            }

            CKDataArray *ph = BML::Engine::TryFind<CKDataArray>(ctx, "PH");
            ph->AddRow();
            int index = ph->GetRowCount() - 1;
            int curSector = (EnsureSession(ctx) && m_CurSector)
                                ? m_CurSector.ReadAs<std::int32_t>(m_Behaviors).ValueOr(0)
                                : 0;
            ph->SetElementValue(index, 0, &curSector);
            static char P_BALL_NAMES[4][13] = {"P_Ball_Paper", "P_Ball_Wood", "P_Ball_Stone",
                                               "P_Box"};
            ph->SetElementStringValue(index, 1, P_BALL_NAMES[m_CurSel]);
            VxMatrix matrix = curObj->GetWorldMatrix();
            ph->SetElementValue(index, 2, &matrix);
            ph->SetElementObject(index, 3, curObj);
            CKBOOL set = false;
            ph->SetElementValue(index, 4, &set);

            CKGroup *depth = BML::Engine::TryFind<CKGroup>(ctx, "DepthTest");
            depth->AddObject(curObj);
            m_TempBalls.emplace_back(index, curObj);
        }

        const int summonedSel = m_CurSel;
        m_CurSel = -1;
        m_CurObj = {};
        (void)m_SummonBlock.Release();

        ctx.Log().Info(std::string("Summoned a ") +
                       (summonedSel < 2    ? (summonedSel == 0 ? "Paper Ball" : "Wood Ball")
                        : summonedSel == 2 ? "Stone Ball"
                                           : "Box"));
    }
}
