#include "NewSpawn.h"

#include <BML/Behavior/Blocks/Physicalize.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <unordered_map>

namespace {
const std::unordered_map<std::string_view, int> kBallNameToId{
    {"Ball_Paper", 0}, {"Ball_Wood", 1}, {"Ball_Stone", 2}};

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

void Unphysicalize(BML::Behavior::Session &s, const BML::Context &c, CK3dEntity *target) {
    if (!s)
        s = BML::Behavior::Session::Open(c).Value();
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
    auto block = BML::Behavior::Blocks::Physicalize::Make(s, std::move(o)).Value();
    (void)block.Call(BML::Behavior::Selector::At(1), BML::Behavior::Ignore()).Value();
}
} // namespace

BML_DEFINE_MOD(NewSpawn, {
    .Id = "NewSpawn",
    .Name = "NewSpawn",
    .Version = "0.0.2",
    .Author = "fluoresce",
    .Description = "\"nsp\" to set a position. shortcut key to tp to the position. "
                   " Thanks for the help of BallanceBug and Swung ",
    .MinimumLoaderVersion = BML_VERSION,
})

void NewSpawn::OnLoad(const BML::Context &ctx) {
    auto cfg = ctx.Config();
    (void)cfg.SetCategoryComment("Main", "Main settings.");

    prop_enabled = cfg.Bool("Main", "Enabled", true, "Enabled to use this mod");
    reset_prop_enabled =
        cfg.Bool("Main", "Prop_Reset", false,
                 "Enable to reset prop when press Transport shortcut key.");
    reset_spirit_enabled = cfg.Bool(
        "Main", "Spirit_Record", true,
        "Enable to record and play spirit ball when press Record shortcut key.");
    prop_key = cfg.Key("Main", "Transport", BML::Key::C,
                       "Set your shortcut key for transporting your ball");
    prop_key_record = cfg.Key("Main", "Record", BML::Key::V,
                              "Set your shortcut key for saving the spirit record");

    (void)ctx.Commands()
        .Register({.Name = "newspawn",
                   .Alias = "nsp",
                   .Description = "Sets your spawn point to tp without reset prop",
                   .Cheat = true},
                  [this](const BML::Command::Call &call) {
                      const auto &c = call.Context();
                      if (!c.Gameplay().IsIngame())
                          return;
                      CK3dEntity *camRef = BML::Engine::TryFind<CK3dEntity>(c, "Cam_OrientRef");
                      if (!camRef)
                          return;
                      VxMatrix spawnMatrix = camRef->GetWorldMatrix();
                      for (int i = 0; i < 4; i++) {
                          std::swap(spawnMatrix[0][i], spawnMatrix[2][i]);
                          spawnMatrix[0][i] = -spawnMatrix[0][i];
                      }
                      if (!m_curSector) {
                          if (CKBehavior *ev = BML::Engine::TryFind<CKBehavior>(c, "Gameplay_Events"))
                              OnEditScript_Gameplay_Events(c, ev);
                      }
                      if (!EnsureSession(c) || !m_curSector)
                          return;
                      const auto sector = m_curSector.ReadAs<std::int32_t>(m_Behaviors);
                      auto *resetpoints = BML::Engine::Borrow(c, m_resetpoints).ValueOr(nullptr);
                      auto *ball = get_curBall(c);
                      if (!sector || !resetpoints || sector.Value() < 1 ||
                          sector.Value() > resetpoints->GetRowCount() ||
                          !ball || !ball->GetName()) {
                          c.HUD().ShowMessage("Could not save an NSpawn point for the current sector.");
                          return;
                      }
                      const auto ballType = kBallNameToId.find(ball->GetName());
                      if (ballType == kBallNameToId.end()) {
                          c.HUD().ShowMessage("Could not save an NSpawn point for this ball type.");
                          return;
                      }

                      std::string spawnMap = map_filename_curlevel;
                      m_SpawnMatrix = spawnMatrix;
                      m_SpawnSector = sector.Value();
                      m_SpawnBallType = ballType->second;
                      m_SpawnMapFilename = std::move(spawnMap);
                      m_IsSpawned = true;
                      {
                          char msg[160];
                          std::snprintf(msg, sizeof(msg),
                                        "Set NSpawn Point to (sector %d, position %g, %g, %g)",
                                        m_SpawnSector, m_SpawnMatrix[3][0], m_SpawnMatrix[3][1],
                                        m_SpawnMatrix[3][2]);
                          c.HUD().ShowMessage(msg);
                      }
                  })
        .Value();

    auto events = ctx.Events();
    (void)events.OnLoadScript(
        [this](const BML::Context &c, const BML::Mod::LoadScriptEvent &event) {
            auto borrowed = BML::Engine::BorrowObject<CKBehavior>(c, event.Script);
            if (!borrowed)
                return;
            auto *script = borrowed.Value();
            if (!script->GetName())
                return;
            if (std::strcmp(script->GetName(), "Gameplay_Ingame") == 0)
                OnEditScript_Gameplay_Ingame(c, script);
            else if (std::strcmp(script->GetName(), "Gameplay_Events") == 0)
                OnEditScript_Gameplay_Events(c, script);
        });

    (void)events.OnBallNavActive([this] { Ball_Active = true; });
    (void)events.OnBallNavInactive([this] { Ball_Active = false; });

    (void)events.OnPostStartMenu([this](const BML::Context &c) {
        if (init)
            return;
        if (!m_curLevel) {
            m_curLevel = BML::Engine::FindRef<CKDataArray>(c, "CurrentLevel").ValueOr({});
            m_checkpoints = BML::Engine::FindRef<CKDataArray>(c, "Checkpoints").ValueOr({});
            m_resetpoints = BML::Engine::FindRef<CKDataArray>(c, "ResetPoints").ValueOr({});
            m_ingameParam = BML::Engine::FindRef<CKDataArray>(c, "IngameParameter").ValueOr({});
        }
        if (!m_curSector) {
            if (CKBehavior *ev = BML::Engine::TryFind<CKBehavior>(c, "Gameplay_Events"))
                OnEditScript_Gameplay_Events(c, ev);
        }
        if (!m_setNewBall || !m_curTrafo || !m_dynamicPos || !m_phyNewBall) {
            if (CKBehavior *script = BML::Engine::TryFind<CKBehavior>(c, "Gameplay_Ingame"))
                OnEditScript_Gameplay_Ingame(c, script);
        }
        init = true;
    });

    (void)events.OnLoadObject(
        [this](const BML::Context &c, const BML::Mod::LoadObjectEvent &event) {
            if (ResourceIs(event.Filename, "3D Entities\\Balls.nmo")) {
                auto *engine = BML::Engine::BorrowContext(c).Value();
                CKDataArray *physBall =
                    BML::Engine::TryFind<CKDataArray>(c, "Physicalize_GameBall");
                for (int i = 0; i < physBall->GetRowCount(); i++) {
                    const char *name = StringCell(*physBall, i, 0);
                    if (!name || !*name)
                        continue;
                    SpiritBall ball;
                    ball.name = name;
                    CK3dObject *src = BML::Engine::TryFind<CK3dObject>(c, name);

                    CKDependencies dep;
                    dep.Resize(40);
                    dep.Fill(0);
                    dep.m_Flags = CK_DEPENDENCIES_CUSTOM;
                    dep[CKCID_OBJECT] =
                        CK_DEPENDENCIES_COPY_OBJECT_NAME | CK_DEPENDENCIES_COPY_OBJECT_UNIQUENAME;
                    dep[CKCID_MESH] = CK_DEPENDENCIES_COPY_MESH_MATERIAL;
                    dep[CKCID_3DENTITY] = CK_DEPENDENCIES_COPY_3DENTITY_MESH;
                    auto *copied = static_cast<CK3dObject *>(engine->CopyObject(src, &dep, "_Spirit"));
                    ball.obj = ToRef(c, copied);
                    for (int j = 0; j < copied->GetMeshCount(); j++) {
                        CKMesh *mesh = copied->GetMesh(j);
                        for (int k = 0; k < mesh->GetMaterialCount(); k++) {
                            CKMaterial *mat = mesh->GetMaterial(k);
                            mat->EnableAlphaBlend();
                            mat->SetSourceBlend(VXBLEND_SRCALPHA);
                            mat->SetDestBlend(VXBLEND_INVSRCALPHA);
                            VxColor color = mat->GetDiffuse();
                            color.a = 0.5f;
                            mat->SetDiffuse(color);
                            ball.materials.push_back(ToRef(c, mat));
                            (void)BML::Engine::SetIC(c, mat);
                        }
                    }
                    m_dualBalls.push_back(std::move(ball));
                }

                c.Log().Info("Created Newspawn Spirit Balls");
            }

            if (!event.IsMap || event.Filename.empty())
                return;
            ++m_LevelGeneration;
            map_filename_curlevel.assign(event.Filename);
        });

    auto resetSpirit = [this](const BML::Context &c) {
        ++m_LevelGeneration;
        StopRecording();
        StopPlaying(c);
        record_save_enable = false;
    };
    (void)events.OnPreResetLevel(resetSpirit);
    (void)events.OnPreExitLevel(resetSpirit);
    (void)events.OnPreEndLevel(resetSpirit);
}

bool NewSpawn::EnsureSession(const BML::Context &ctx) {
    if (m_Behaviors)
        return true;
    auto opened = BML::Behavior::Session::Open(ctx);
    if (!opened) {
        ctx.Log().Warn("Failed to open Behavior session for NewSpawn: " +
                       opened.GetStatus().Message);
        return false;
    }
    m_Behaviors = std::move(opened).Value();
    return true;
}

void NewSpawn::OnEditScript_Gameplay_Ingame(const BML::Context &ctx, CKBehavior *script) {
    m_dynamicPos.Reset();
    m_phyNewBall.Reset();
    m_setNewBall.Reset();
    m_curTrafo.Reset();

    if (!script || !EnsureSession(ctx))
        return;
    auto graph = m_Behaviors.Inspect(script);
    if (!graph) {
        ctx.Log().Warn("Failed to inspect Gameplay_Ingame for NewSpawn: " +
                       graph.GetStatus().Message);
        return;
    }
    if (auto ballMgr = graph->FindFirst("BallManager")) {
        if (auto dyn = graph->FindNext(*ballMgr, "TT Set Dynamic Position"))
            m_dynamicPos = dyn->Live();
        if (auto bmGraph = graph->Inspect(*ballMgr)) {
            if (auto newBall = bmGraph->FindFirst("New Ball")) {
                if (auto nbGraph = bmGraph->Inspect(*newBall)) {
                    if (auto phy = nbGraph->FindFirst("physicalize new Ball"))
                        m_phyNewBall = phy->Live();
                }
            }
        }
    }
    if (auto trafoMgr = graph->FindFirst("Trafo Manager")) {
        if (auto tmGraph = graph->Inspect(*trafoMgr)) {
            if (auto setNewBall = tmGraph->FindFirst("set new Ball")) {
                m_setNewBall = setNewBall->Live();
                if (auto snbGraph = tmGraph->Inspect(*setNewBall)) {
                    if (auto sop = snbGraph->FindFirst("Switch On Parameter"))
                        m_curTrafo = sop->Pin(0).Live(BML::Behavior::SlotSource::Direct);
                }
            }
        }
    }
}

void NewSpawn::OnEditScript_Gameplay_Events(const BML::Context &ctx, CKBehavior *script) {
    m_curSector.Reset();
    if (!script || !EnsureSession(ctx))
        return;
    auto graph = m_Behaviors.Inspect(script);
    if (!graph) {
        ctx.Log().Warn("Failed to inspect Gameplay_Events for NewSpawn: " +
                       graph.GetStatus().Message);
        return;
    }
    if (auto next = graph->FindNext(graph->Root().In(0)))
        m_curSector = next->Pout(0).Destination(0);
}

int NewSpawn::GetCurrentBall(const BML::Context &ctx) {
    CKObject *ball = get_curBall(ctx);
    if (ball && ball->GetName()) {
        const std::string_view ballName = ball->GetName();
        const int count = static_cast<int>(m_dualBalls.size());
        for (int i = 0; i < count; i++) {
            if (m_dualBalls[i].name == ballName)
                return i;
        }
    }
    return 0;
}

void NewSpawn::SetCurrentBall(const BML::Context &ctx, int curBall) {
    m_playBall = static_cast<size_t>(curBall);
    for (auto &ball : m_dualBalls) {
        if (auto *ptr = BML::Engine::Borrow(ctx, ball.obj).ValueOr(nullptr))
            ptr->Show(CKHIDE);
    }
}

void NewSpawn::StopRecording(bool save_data) {
    m_isRecording = false;
    if (save_data) {
        m_play = m_record;
        record_exist = true;
    } else {
        m_record.trafo.clear();
        m_record.trafo.shrink_to_fit();
        m_record.states.clear();
        m_record.states.shrink_to_fit();
    }
}

void NewSpawn::StopPlaying(const BML::Context &ctx) {
    m_isPlaying = false;

    for (auto &ball : m_dualBalls) {
        if (auto *ptr = BML::Engine::Borrow(ctx, ball.obj).ValueOr(nullptr))
            ptr->Show(CKHIDE);
    }
}

void NewSpawn::StartRecording(const BML::Context &ctx) {
    m_isRecording = true;
    m_recordTimer = 0;
    m_srtimer = 0;
    m_curBall = static_cast<size_t>(GetCurrentBall(ctx));
    m_record.trafo.emplace_back(0, static_cast<int>(m_curBall));
}

void NewSpawn::StartPlaying(const BML::Context &ctx) {
    if (record_exist) {
        m_isPlaying = true;
        m_playTimer = -1000.0f / TICK_SPEED;
        m_playFrame = 0;
        m_playTrafo = 1;
        SetCurrentBall(ctx, m_play.trafo[0].second);
    }
}

void NewSpawn::OnProcess(const BML::Context &ctx) {
    const bool enabled = prop_enabled.Get();
    const bool resetEnabled = reset_prop_enabled.Get();
    const bool spiritEnabled = reset_spirit_enabled.Get();
    if (!(enabled && ctx.Gameplay().CheatEnabled().ValueOr(false) && ctx.Gameplay().IsPlaying()))
        return;

    auto *engine = BML::Engine::BorrowContext(ctx).ValueOr(nullptr);
    if (!engine)
        return;
    auto *curLevel = BML::Engine::Borrow(ctx, m_curLevel).ValueOr(nullptr);
    auto *resetpoints = BML::Engine::Borrow(ctx, m_resetpoints).ValueOr(nullptr);
    auto *checkpoints = BML::Engine::Borrow(ctx, m_checkpoints).ValueOr(nullptr);
    auto *ingameParam = BML::Engine::Borrow(ctx, m_ingameParam).ValueOr(nullptr);

    if (ctx.Input().IsKeyPressed(prop_key.Get()) && Ball_Active) {
        if (!m_IsSpawned) {
            ctx.HUD().ShowMessage("You have not set up a nsp point.");
            return;
        }
        if (m_SpawnMapFilename != map_filename_curlevel) {
            ctx.HUD().ShowMessage("the nsp point you set is not in this level.");
            return;
        }

        int set_sector = m_SpawnSector;
        if (!m_curSector) {
            if (CKBehavior *ev = BML::Engine::TryFind<CKBehavior>(ctx, "Gameplay_Events"))
                OnEditScript_Gameplay_Events(ctx, ev);
        }
        if (!EnsureSession(ctx) || !m_curSector || !curLevel || !resetpoints ||
            !ingameParam || !checkpoints)
            return;
        const auto observedSector = m_curSector.ReadAs<std::int32_t>(m_Behaviors);
        if (!observedSector || observedSector.Value() < 1 ||
            observedSector.Value() > resetpoints->GetRowCount() ||
            set_sector < 1 || set_sector > resetpoints->GetRowCount()) {
            ctx.HUD().ShowMessage("Could not restore the NSpawn point for this sector.");
            return;
        }
        int cur_sector = observedSector.Value();

        if (set_sector != cur_sector) {
            const auto mgrRef = BML::Engine::FindRef<CKBehavior>(ctx, "Gameplay_SectorManager");
            VxMatrix matrix, oldMatrix;
            int oldSector = 0, oldPreviousSector = 0;
            if (!mgrRef ||
                resetpoints->GetColumnType(0) != CKARRAYTYPE_PARAMETER ||
                resetpoints->GetColumnParameterGuid(0) != CKPGUID_MATRIX ||
                curLevel->GetColumnType(3) != CKARRAYTYPE_PARAMETER ||
                curLevel->GetColumnParameterGuid(3) != CKPGUID_MATRIX ||
                ingameParam->GetColumnType(1) != CKARRAYTYPE_INT ||
                ingameParam->GetColumnType(2) != CKARRAYTYPE_INT ||
                !resetpoints->GetElementValue(set_sector - 1, 0, &matrix) ||
                !curLevel->GetElementValue(0, 3, &oldMatrix) ||
                !ingameParam->GetElementValue(0, 1, &oldSector) ||
                !ingameParam->GetElementValue(0, 2, &oldPreviousSector)) {
                ctx.HUD().ShowMessage("Could not prepare the NSpawn sector change.");
                return;
            }

            const auto sectorMgr = BML::Behavior::LiveNode::FromScript(mgrRef.Value().Raw());
            if (!m_curSector.Write(m_Behaviors, static_cast<std::int32_t>(set_sector))) {
                ctx.HUD().ShowMessage("Could not write the NSpawn sector.");
                return;
            }
            if (!curLevel->SetElementValue(0, 3, &matrix) ||
                !ingameParam->SetElementValue(0, 1, &set_sector) ||
                !ingameParam->SetElementValue(0, 2, &cur_sector) ||
                !sectorMgr.ActivateSceneReset(m_Behaviors)) {
                const bool matrixRestored = curLevel->SetElementValue(0, 3, &oldMatrix);
                const bool sectorRestored = ingameParam->SetElementValue(0, 1, &oldSector);
                const bool previousRestored = ingameParam->SetElementValue(0, 2, &oldPreviousSector);
                const auto graphRestored =
                    m_curSector.Write(m_Behaviors, static_cast<std::int32_t>(cur_sector));
                if (!matrixRestored || !sectorRestored || !previousRestored || !graphRestored)
                    ctx.Log().Warn("Could not fully restore the previous NSpawn sector.");
                ctx.HUD().ShowMessage("Could not activate the NSpawn sector.");
                return;
            }

            (void)ctx.Timers().EveryTicks(
                1, [this, set_sector, sectorMgr, level = m_LevelGeneration](const BML::Context &tc) {
                    if (level != m_LevelGeneration)
                        return false;
                    const auto active = sectorMgr.IsActive(m_Behaviors);
                    if (!active)
                        return false;
                    if (active.Value())
                        return true;

                    (void)tc.Timers().AfterTicks(2, [this, set_sector, level](const BML::Context &tc2) {
                        if (level != m_LevelGeneration)
                            return;
                        auto *cLevel = BML::Engine::Borrow(tc2, m_curLevel).ValueOr(nullptr);
                        auto *cCheckpoints =
                            BML::Engine::Borrow(tc2, m_checkpoints).ValueOr(nullptr);
                        auto *eng = BML::Engine::BorrowContext(tc2).ValueOr(nullptr);
                        if (!cLevel || !cCheckpoints || !eng || !eng->GetCurrentScene())
                            return;
                        CKBOOL active = false;
                        cLevel->SetElementValue(0, 4, &active);

                        CK_ID flameId = 0;
                        cCheckpoints->GetElementValue(set_sector % 2, 1, &flameId);
                        auto *flame = static_cast<CK3dEntity *>(eng->GetObject(flameId));
                        if (flame && flame->GetScript(0))
                            eng->GetCurrentScene()->Activate(flame->GetScript(0), true);

                        flameId = 0;
                        cCheckpoints->GetElementValue(set_sector - 1, 1, &flameId);
                        flame = static_cast<CK3dEntity *>(eng->GetObject(flameId));
                        if (flame && flame->GetScript(0))
                            eng->GetCurrentScene()->Activate(flame->GetScript(0), true);

                        if (set_sector > cCheckpoints->GetRowCount()) {
                            CKMessageManager *mm = eng->GetMessageManager();
                            CKMessageType msg = mm->AddMessageType("last Checkpoint reached");
                            mm->SendMessageSingle(
                                msg, BML::Engine::TryFind<CKGroup>(tc2, "All_Sound"));
                        } else {
                            (void)tc2.Timers().AfterTicks(
                                2, [this, set_sector, level, flameRef = ToRef(tc2, flame)](
                                       const BML::Context &tc3) {
                                    if (level != m_LevelGeneration)
                                        return;
                                    auto *f = BML::Engine::Borrow(tc3, flameRef).ValueOr(nullptr);
                                    auto *cLevel3 =
                                        BML::Engine::Borrow(tc3, m_curLevel).ValueOr(nullptr);
                                    auto *cCheckpoints3 =
                                        BML::Engine::Borrow(tc3, m_checkpoints).ValueOr(nullptr);
                                    auto *eng3 = BML::Engine::BorrowContext(tc3).ValueOr(nullptr);
                                    if (!f || !cLevel3 || !cCheckpoints3 || !eng3 ||
                                        !eng3->GetCurrentScene() || !f->GetScript(0))
                                        return;
                                    VxMatrix matrix;
                                    if (!cCheckpoints3->GetElementValue(set_sector - 1, 0, &matrix))
                                        return;
                                    f->SetWorldMatrix(matrix);
                                    CKBOOL active3 = true;
                                    cLevel3->SetElementValue(0, 4, &active3);
                                    eng3->GetCurrentScene()->Activate(f->GetScript(0), true);
                                    (void)BML::Engine::Show(tc3, f, BML::ShowOption::Show, true);
                                });
                        }
                    });

                    return false;
                });
        }

        record_save_enable = true;
        StopRecording();
        StopPlaying(ctx);

        if (CKDataArray *ph = BML::Engine::TryFind<CKDataArray>(ctx, "PH")) {
            for (int i = 0; i < ph->GetRowCount(); i++) {
                CKBOOL set = true;
                const char *name = StringCell(*ph, i, 1);
                if (name && std::string_view(name) == "P_Extra_Point")
                    ph->SetElementValue(i, 4, &set);
            }
        }

        if (resetEnabled && ingameParam && m_curSector && m_Behaviors) {
            if (auto sectorNow = m_curSector.ReadAs<std::int32_t>(m_Behaviors)) {
                int sectorVal = sectorNow.Value();
                ingameParam->SetElementValue(0, 1, &sectorVal);
                ingameParam->SetElementValue(0, 2, &sectorVal);
            }
            if (auto mgrRef = BML::Engine::FindRef<CKBehavior>(ctx, "Gameplay_SectorManager")) {
                const auto sectorMgr = BML::Behavior::LiveNode::FromScript(mgrRef.Value().Raw());
                (void)sectorMgr.ActivateSceneReset(m_Behaviors);
            }
        }

        CKMessageManager *mm = engine->GetMessageManager();
        CKMessageType ballDeact = mm->AddMessageType("BallNav deactivate");
        mm->SendMessageSingle(ballDeact, BML::Engine::TryFind<CKGroup>(ctx, "All_Gameplay"));
        mm->SendMessageSingle(ballDeact, BML::Engine::TryFind<CKGroup>(ctx, "All_Sound"));
        if (m_Behaviors && m_dynamicPos)
            (void)m_dynamicPos.ActivateInput(m_Behaviors, 1);
        auto *current_ball = get_curBall(ctx);

        const auto resetTimer = ctx.Timers().AfterTicks(
            2, [this, ballRef = ToRef(ctx, current_ball), ballDeact, level = m_LevelGeneration,
                spawnMatrix = m_SpawnMatrix, spawnBallType = m_SpawnBallType](const BML::Context &tc) {
                if (level != m_LevelGeneration)
                    return;
                auto *cBall = BML::Engine::Borrow(tc, ballRef).ValueOr(nullptr);
                auto *eng = BML::Engine::BorrowContext(tc).ValueOr(nullptr);
                if (!m_Behaviors || !m_dynamicPos)
                    return;
                if (!cBall || !eng || !m_phyNewBall || !m_curTrafo || !m_setNewBall) {
                    (void)m_dynamicPos.ActivateInput(m_Behaviors, 0);
                    return;
                }

                static constexpr const char *kTrafoTypes[3] = {"paper", "wood", "stone"};
                const auto previous = m_curTrafo.ReadAs<std::string>(m_Behaviors);
                if (!previous || !m_curTrafo.Write(m_Behaviors, kTrafoTypes[spawnBallType])) {
                    (void)m_dynamicPos.ActivateInput(m_Behaviors, 0);
                    tc.Log().Warn("Could not write the NSpawn ball transformation.");
                    return;
                }

                Unphysicalize(m_Behaviors, tc, cBall);

                cBall->SetWorldMatrix(spawnMatrix);
                CK3dEntity *camMF = BML::Engine::TryFind<CK3dEntity>(tc, "Cam_MF");
                if (camMF) {
                    (void)BML::Engine::RestoreIC(tc, camMF, true);
                    camMF->SetWorldMatrix(spawnMatrix);
                }

                (void)m_dynamicPos.ActivateInput(m_Behaviors, 0);
                (void)m_phyNewBall.ActivateInput(m_Behaviors, 0, true, true);
                CKMessageManager *mm2 = eng->GetMessageManager();
                mm2->SendMessageSingle(ballDeact, BML::Engine::TryFind<CKGroup>(tc, "All_Gameplay"));
                mm2->SendMessageSingle(ballDeact, BML::Engine::TryFind<CKGroup>(tc, "All_Sound"));

                CK3dEntity *curBall = get_curBall(tc);
                if (curBall)
                    Unphysicalize(m_Behaviors, tc, curBall);
                if (!m_setNewBall.ActivateInput(m_Behaviors, 0)) {
                    const auto restored = m_curTrafo.Write(m_Behaviors, previous.Value());
                    if (!restored)
                        tc.Log().Warn("Could not restore the previous NSpawn ball transformation.");
                    tc.Log().Warn("Could not activate the NSpawn ball transformation.");
                    return;
                }
                tc.Log().Info("NewSpawn Reset Ball");
            });
        if (!resetTimer) {
            if (m_Behaviors && m_dynamicPos)
                (void)m_dynamicPos.ActivateInput(m_Behaviors, 0);
            ctx.Log().Warn("Could not schedule the NSpawn ball reset.");
            return;
        }

        if (spiritEnabled) {
            StartRecording(ctx);
            StartPlaying(ctx);
        }
    }

    if (!spiritEnabled || !curLevel)
        return;

    constexpr float delta = 1000.0f / TICK_SPEED;

    if (m_isRecording) {
        const float dt = engine->GetTimeManager()->GetLastDeltaTime();
        m_srtimer += dt;
        m_recordTimer += dt;
        m_recordTimer = (std::min)(m_recordTimer, 1000.0f);

        while (m_recordTimer > 0) {
            m_recordTimer -= delta;

            int curBall = GetCurrentBall(ctx);
            if (curBall != static_cast<int>(m_curBall))
                m_record.trafo.emplace_back(static_cast<int>(m_record.states.size()), curBall);

            m_curBall = static_cast<size_t>(curBall);

            auto *ball = static_cast<CK3dObject *>(curLevel->GetElementObject(0, 1));
            if (ball) {
                Record::State state;
                ball->GetPosition(&state.pos);
                ball->GetQuaternion(&state.rot);
                m_record.states.push_back(state);
            }
        }
        if (m_srtimer > 1000 * 1800) {
            ctx.Log().Info("NewSpawn Record is longer than half hour, stop recording");
            StopPlaying(ctx);
            StopRecording(true);
        }
    }

    if (m_isPlaying) {
        m_playTimer += engine->GetTimeManager()->GetLastDeltaTime();
        m_playTimer = (std::min)(m_playTimer, 1000.0f);

        while (m_playTimer > 0) {
            m_playTimer -= delta;
            m_playFrame++;

            auto &trafos = m_play.trafo;
            if (m_playTrafo < trafos.size()) {
                auto &trafo = trafos[m_playTrafo];
                if (m_playFrame == static_cast<size_t>(trafo.first)) {
                    SetCurrentBall(ctx, trafo.second);
                    m_playTrafo++;
                }
            }
        }

        auto &states = m_play.states;
        if (!states.empty() && m_playFrame < states.size() - 1) {
            if (m_playFrame >= 1 && m_playBall < m_dualBalls.size()) {
                CKObject *playerBall = curLevel->GetElementObject(0, 1);
                CK3dObject *ball = BML::Engine::Borrow(ctx, m_dualBalls[m_playBall].obj).ValueOr(nullptr);
                if (ball && playerBall) {
                    ball->Show(playerBall->IsVisible() ? CKSHOW : CKHIDE);

                    const float portion = (m_playTimer / delta + 1);
                    const Record::State &cur = states[m_playFrame];
                    Record::State &next = states[m_playFrame + 1];
                    const VxVector position = (next.pos - cur.pos) * portion + cur.pos;
                    const VxQuaternion rotation = Slerp(portion, cur.rot, next.rot);
                    ball->SetPosition(&position);
                    ball->SetQuaternion(&rotation);
                }
            }
        } else {
            StopPlaying(ctx);
        }
    }

    if (ctx.Input().IsKeyPressed(prop_key_record.Get())) {
        if (record_save_enable) {
            StopPlaying(ctx);
            StopRecording(true);
            ctx.HUD().ShowMessage("record is updated.");
        } else {
            ctx.HUD().ShowMessage(
                "Please use transport shortcut key to reset the ball position first.");
        }
    }
}
