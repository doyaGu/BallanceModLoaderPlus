#include "NewSpawn.h"
#include "../Common/Checkpoint.h"

IMod *BMLEntry(IBML *bml) {
    return new NewSpawn(bml);
}

void BMLExit(IMod *mod) {
    delete mod;
}

void NewSpawn::OnLoad() {
    cmdspawnp_ptr = new CommandNewSpawn(this);
    m_BML->RegisterCommand(cmdspawnp_ptr);
    GetConfig()->SetCategoryComment("Main", "Main settings.");

    prop_enabled = GetConfig()->GetProperty("Main", "Enabled");
    prop_enabled->SetDefaultBoolean(true);
    prop_enabled->SetComment("Enabled to use this mod");
    enabled = prop_enabled->GetBoolean();

    reset_prop_enabled = GetConfig()->GetProperty("Main", "Prop_Reset");
    reset_prop_enabled->SetDefaultBoolean(false);
    reset_prop_enabled->SetComment("Enable to reset prop when press Transport shortcut key.");
    reset_enabled = reset_prop_enabled->GetBoolean();

    reset_spirit_enabled = GetConfig()->GetProperty("Main", "Spirit_Record");
    reset_spirit_enabled->SetDefaultBoolean(true);
    reset_spirit_enabled->SetComment("Enable to record and play spirit ball when press Record shortcut key.");
    spirit_enabled = reset_spirit_enabled->GetBoolean();

    prop_key = GetConfig()->GetProperty("Main", "Transport");
    prop_key->SetDefaultKey(CKKEY_C);
    prop_key->SetComment("Set your shortcut key for transporting your ball");
    key_prop = prop_key->GetKey();

    prop_key_record = GetConfig()->GetProperty("Main", "Record");
    prop_key_record->SetDefaultKey(CKKEY_V);
    prop_key_record->SetComment("Set your shortcut key for saving the spirit record");
    key_record = prop_key_record->GetKey();

    input_manager = m_BML->GetInputManager();
}

void NewSpawn::OnModifyConfig(const char *category, const char *key, IProperty *prop) {
    enabled = prop_enabled->GetBoolean();
    reset_enabled = reset_prop_enabled->GetBoolean();
    spirit_enabled = reset_spirit_enabled->GetBoolean();
    if (!enabled)
        m_CancelTransport = true;
    if (!enabled || !spirit_enabled)
        StopSpirit();
    if (prop == prop_key) {
        key_prop = prop->GetKey();
    }
    if (prop == prop_key_record) {
        key_record = prop->GetKey();
    }
}

void NewSpawn::OnLoadScript(const char *filename, CKBehavior *script) {
    if (strcmp(script->GetName(), "Gameplay_Ingame") == 0) {
        CKBehavior *ballMgr = ScriptHelper::FindFirstBB(script, "BallManager");
        CKBehavior *newBall = ScriptHelper::FindFirstBB(ballMgr, "New Ball");
        m_dynamicPos = ScriptHelper::FindNextBB(script, ballMgr, "TT Set Dynamic Position");
        m_phyNewBall = ScriptHelper::FindFirstBB(newBall, "physicalize new Ball");
    }
}

void NewSpawn::OnBallNavActive() {
    Ball_Active = true;
}

void NewSpawn::OnBallNavInactive() {
    Ball_Active = false;
}

void NewSpawn::OnPostStartMenu() {
    m_Level.Reset();
    m_curLevel = m_BML->GetArrayByName("CurrentLevel");
    m_checkpoints = m_BML->GetArrayByName("Checkpoints");
    m_resetpoints = m_BML->GetArrayByName("ResetPoints");
    m_ingameParam = m_BML->GetArrayByName("IngameParameter");
    auto *events = m_BML->GetScriptByName("Gameplay_Events");
    auto *id = events ? ScriptHelper::FindNextBB(events, events->GetInput(0)) : nullptr;
    auto *out = id ? id->GetOutputParameter(0) : nullptr;
    m_curSector = out ? out->GetDestination(0) : nullptr;

    auto *script = m_BML->GetScriptByName("Gameplay_Ingame");
    auto *manager = script ? ScriptHelper::FindFirstBB(script, "Trafo Manager") : nullptr;
    m_setNewBall = manager ? ScriptHelper::FindFirstBB(manager, "set new Ball") : nullptr;
    auto *sop = m_setNewBall ? ScriptHelper::FindFirstBB(m_setNewBall, "Switch On Parameter") : nullptr;
    auto *pin = sop ? sop->GetInputParameter(0) : nullptr;
    m_curTrafo = pin ? pin->GetDirectSource() : nullptr;
}

void NewSpawn::OnLoadObject(const char *filename, CKBOOL isMap, const char *masterName, CK_CLASSID filterClass,
                            CKBOOL addtoscene, CKBOOL reuseMeshes, CKBOOL reuseMaterials, CKBOOL dynamic,
                            XObjectArray *objArray, CKObject *masterObj) {
    if (!strcmp(filename, "3D Entities\\Balls.nmo")) {
        CKDataArray *physBall = m_BML->GetArrayByName("Physicalize_GameBall");
        for (int i = 0; i < physBall->GetRowCount(); i++) {
            SpiritBall ball;
            ball.name.resize(physBall->GetElementStringValue(i, 0, nullptr), '\0');
            physBall->GetElementStringValue(i, 0, &ball.name[0]);
            ball.name.pop_back();
            ball.obj = m_BML->Get3dObjectByName(ball.name.c_str());

            CKDependencies dep;
            dep.Resize(40);
            dep.Fill(0);
            dep.m_Flags = CK_DEPENDENCIES_CUSTOM;
            dep[CKCID_OBJECT] = CK_DEPENDENCIES_COPY_OBJECT_NAME | CK_DEPENDENCIES_COPY_OBJECT_UNIQUENAME;
            dep[CKCID_MESH] = CK_DEPENDENCIES_COPY_MESH_MATERIAL;
            dep[CKCID_3DENTITY] = CK_DEPENDENCIES_COPY_3DENTITY_MESH;
            ball.obj = static_cast<CK3dObject *>(m_BML->GetCKContext()->CopyObject(ball.obj, &dep, "_Spirit"));
            for (int j = 0; j < ball.obj->GetMeshCount(); j++) {
                CKMesh *mesh = ball.obj->GetMesh(j);
                for (int k = 0; k < mesh->GetMaterialCount(); k++) {
                    CKMaterial *mat = mesh->GetMaterial(k);
                    mat->EnableAlphaBlend();
                    mat->SetSourceBlend(VXBLEND_SRCALPHA);
                    mat->SetDestBlend(VXBLEND_INVSRCALPHA);
                    VxColor color = mat->GetDiffuse();
                    color.a = 0.5f;
                    mat->SetDiffuse(color);
                    ball.materials.push_back(mat);
                    m_BML->SetIC(mat);
                }
            }
            m_dualBalls.push_back(ball);
        }

        GetLogger()->Info("Created Newspawn Spirit Balls");
    }

    if (!isMap || filename[0] == '\0')
        return;

    m_Level.Reset();
    set_map_filename_curlevel(filename);
}

int NewSpawn::GetCurrentBall() {
    //get and return the balltype number
    CKObject *ball = m_curLevel->GetElementObject(0, 1);
    if (ball) {
        const std::string ballName = ball->GetName();
        const int count = static_cast<int>(m_dualBalls.size());
        for (int i = 0; i < count; i++) {
            if (m_dualBalls[i].name == ballName)
                return i;
        }
    }
    return 0;
}

void NewSpawn::SetCurrentBall(int curBall) {
    m_playBall = curBall;
    for (auto &ball: m_dualBalls)
        ball.obj->Show(CKHIDE);
}

bool NewSpawn::StopRecording(bool save_data) {
    if (save_data && (!m_isRecording || m_record.states.empty() || m_record.trafo.empty()))
        return false;
    m_isRecording = false;
    if (save_data)
        m_play = std::move(m_record);
    m_record = {};
    return true;
}

void NewSpawn::StopPlaying() {
    m_isPlaying = false;

    for (auto &ball: m_dualBalls)
        ball.obj->Show(CKHIDE);
}

void NewSpawn::StartRecording() {
    m_isRecording = true;
    m_recordTimer = 0;
    m_srtimer = 0;
    m_curBall = GetCurrentBall();
    m_record.trafo.emplace_back(0, m_curBall);
}

void NewSpawn::StartPlaying() {
    if (!m_play.trafo.empty() && !m_play.states.empty()) {
        m_isPlaying = true;
        m_playTimer = -1000.0f / TICK_SPEED;
        m_playFrame = 0;
        m_playTrafo = 1;
        SetCurrentBall(m_play.trafo[0].second);
    }
}

bool NewSpawn::RestoreSector(int set_sector) {
    int cur_sector = ScriptHelper::GetParamValue<int>(m_curSector);

    CKContext *ctx = m_BML->GetCKContext();
    if (set_sector != cur_sector) {
        VxMatrix matrix;
        auto *sectorMgr = m_BML->GetScriptByName("Gameplay_SectorManager");
        if (!sectorMgr || !ctx->GetCurrentScene() || !m_resetpoints || !m_checkpoints ||
            set_sector < 1 || set_sector > m_resetpoints->GetRowCount() ||
            !m_resetpoints->GetElementValue(set_sector - 1, 0, &matrix))
            return false;
        m_curLevel->SetElementValue(0, 3, &matrix);

        m_ingameParam->SetElementValue(0, 1, &set_sector);
        m_ingameParam->SetElementValue(0, 2, &cur_sector);
        ScriptHelper::SetParamValue(m_curSector, set_sector);

        ctx->GetCurrentScene()->Activate(sectorMgr, true);

        AfterSectorChange(m_BML, m_Level, BML::Context(this), set_sector,
                          sectorMgr, m_curLevel, m_checkpoints, [] {});
    }

    CKDataArray *ph = m_BML->GetArrayByName("PH");
    for (int i = 0; ph && i < ph->GetRowCount(); i++) {
        CKBOOL set = true;
        char name[100];
        ph->GetElementStringValue(i, 1, name);
        if (!strcmp(name, "P_Extra_Point"))
            ph->SetElementValue(i, 4, &set);
    }

    //[transport] Reset props
    if (reset_enabled) {
        m_ingameParam->SetElementValueFromParameter(0, 1, m_curSector);
        m_ingameParam->SetElementValueFromParameter(0, 2, m_curSector);
        CKBehavior *sectorMgr = m_BML->GetScriptByName("Gameplay_SectorManager");
        if (sectorMgr && ctx->GetCurrentScene())
            ctx->GetCurrentScene()->Activate(sectorMgr, true);
    }
    return true;
}

void NewSpawn::OnProcess() {
    if (!(enabled && m_BML->IsCheatEnabled() && m_BML->IsPlaying()))
        return;
    if (input_manager->IsKeyPressed(key_prop) && Ball_Active) {
        //[transport] no nsp or no set level: return
        if (!(cmdspawnp_ptr->get_is_spawned())) {
            m_BML->SendIngameMessage("You have not set up a nsp point.");
            return;
        }
        if (cmdspawnp_ptr->get_map_filename_setlevel() != get_map_filename_curlevel()) {
            m_BML->SendIngameMessage("the nsp point you set is not in this level.");
            return;
        }

        auto *current_ball = get_curBall();
        if (!current_ball || !m_curSector || !m_ingameParam || !m_dynamicPos || !m_phyNewBall || !m_setNewBall || !m_curTrafo)
            return;
        StopSpirit();
        const auto request = ++m_TransportId;
        m_CancelTransport = false;
        CKContext *ctx = m_BML->GetCKContext();
        //[transport] Ball position transport
        CKMessageManager *mm = m_BML->GetMessageManager();
        CKMessageType ballDeact = mm->AddMessageType("BallNav deactivate");
        mm->SendMessageSingle(ballDeact, m_BML->GetGroupByName("All_Gameplay"));
        mm->SendMessageSingle(ballDeact, m_BML->GetGroupByName("All_Sound"));
        m_dynamicPos->ActivateInput(1);
        m_dynamicPos->Activate();
        auto alive = m_Level.Watch(BML::Context(this), ctx, m_dynamicPos);
        auto valid = m_Level.Watch(BML::Context(this), ctx, m_curLevel, current_ball, m_phyNewBall,
                                   m_setNewBall, m_curTrafo, m_curSector, m_ingameParam);
        m_BML->AddTimer(2ul, [this, request, current_ball, alive, valid, ballDeact,
                              sector = cmdspawnp_ptr->get_curSector(),
                              matrix = cmdspawnp_ptr->get_matrix(),
                              type = cmdspawnp_ptr->get_ball_type()]() mutable {
            if (!alive() || request != m_TransportId)
                return;
            auto *mm = m_BML->GetMessageManager();
            auto *camMF = m_BML->Get3dEntityByName("Cam_MF");
            if (m_CancelTransport || !m_BML->IsCheatEnabled() || !valid() || get_curBall() != current_ball ||
                !m_phyNewBall->GetParent() || !camMF || !RestoreSector(sector)) {
                // Balance the queued deactivation even if cheats were re-enabled before this tick.
                m_dynamicPos->ActivateInput(0);
                m_dynamicPos->Activate();
                const auto activate = mm->AddMessageType("BallNav activate");
                mm->SendMessageSingle(activate, m_BML->GetGroupByName("All_Gameplay"));
                mm->SendMessageSingle(activate, m_BML->GetGroupByName("All_Sound"));
                StopSpirit();
                return;
            }
            ExecuteBB::Unphysicalize(current_ball);
            current_ball->SetWorldMatrix(matrix);
            m_BML->RestoreIC(camMF, true);
            camMF->SetWorldMatrix(matrix);

            m_dynamicPos->ActivateInput(0);
            m_dynamicPos->Activate();
            m_phyNewBall->ActivateInput(0);
            m_phyNewBall->Activate();
            m_phyNewBall->GetParent()->Activate();
            mm->SendMessageSingle(ballDeact, m_BML->GetGroupByName("All_Gameplay"));
            mm->SendMessageSingle(ballDeact, m_BML->GetGroupByName("All_Sound"));

            //[transport] Ball type reset
            CK3dEntity *curBall = get_curBall();
            if (!curBall)
                return;
            ExecuteBB::Unphysicalize(curBall);
            static char trafoTypes[3][6] = {"paper", "wood", "stone"};
            SetParamString(m_curTrafo, trafoTypes[type]);
            m_setNewBall->ActivateInput(0);
            m_setNewBall->Activate();
            GetLogger()->Info("NewSpawn Reset Ball");
        });

        //[spirit] Transport end, start recording and playing if enable
        if (spirit_enabled) {
            StartRecording();
            StartPlaying();
        }
    }

    if (!spirit_enabled)
        return;

    constexpr float delta = 1000.0f / TICK_SPEED;

    //[spirit] Recording
    if (m_isRecording) {
        m_srtimer += m_BML->GetTimeManager()->GetLastDeltaTime();

        m_recordTimer += m_BML->GetTimeManager()->GetLastDeltaTime();
        m_recordTimer = (std::min)(m_recordTimer, 1000.0f);

        while (m_recordTimer > 0) {
            m_recordTimer -= delta;

            int curBall = GetCurrentBall();
            if (curBall != m_curBall)
                m_record.trafo.emplace_back(m_record.states.size(), curBall);

            m_curBall = curBall;

            auto *ball = static_cast<CK3dObject *>(m_curLevel->GetElementObject(0, 1));
            if (ball) {
                Record::State state;
                ball->GetPosition(&state.pos);
                ball->GetQuaternion(&state.rot);
                m_record.states.push_back(state);
            }
        }
        if (m_srtimer > 1000 * 1800) {
            GetLogger()->Info("NewSpawn Record is longer than half hour, stop recording");
            StopPlaying();
            if (!StopRecording(true))
                StopRecording();
        }
    }

    //[spirit] Playing
    if (m_isPlaying) {
        m_playTimer += m_BML->GetTimeManager()->GetLastDeltaTime();
        m_playTimer = (std::min)(m_playTimer, 1000.0f);

        while (m_playTimer > 0) {
            m_playTimer -= delta;
            m_playFrame++;

            auto &trafos = m_play.trafo;
            if (m_playTrafo < trafos.size()) {
                auto &trafo = trafos[m_playTrafo];
                if (m_playFrame == trafo.first) {
                    SetCurrentBall(trafo.second);
                    m_playTrafo++;
                }
            }
        }

        auto &states = m_play.states;
        if (m_playFrame + 1 < states.size()) {
            if (m_playFrame >= 1) {
                if (m_playBall >= 0 && m_playBall < m_dualBalls.size()) {
                    CKObject *playerBall = m_curLevel->GetElementObject(0, 1);
                    CK3dObject *ball = m_dualBalls[m_playBall].obj;
                    ball->Show(playerBall && playerBall->IsVisible() ? CKSHOW : CKHIDE);

                    const float portion = (m_playTimer / delta + 1);
                    const Record::State &cur = states[m_playFrame];
                    Record::State &next = states[m_playFrame + 1];
                    const VxVector position = (next.pos - cur.pos) * portion + cur.pos;
                    const VxQuaternion rotation = Slerp(portion, cur.rot, next.rot);
                    ball->SetPosition(&position);
                    ball->SetQuaternion(&rotation);
                }
            }
        } else StopPlaying();
    }

    //[spirit] Recording saving
    if (input_manager->IsKeyPressed(key_record)) {
        if (StopRecording(true)) {
            StopPlaying();
            m_BML->SendIngameMessage("record is updated.");
        } else {
            m_BML->SendIngameMessage("Please use transport shortcut key to reset the ball position first.");
        }
    }
}

void CommandNewSpawn::Execute(IBML *bml, const std::vector<std::string> &args) {
    if (bml->IsIngame()) {
        //get spawn position
        CK3dEntity *camRef = bml->Get3dEntityByName("Cam_OrientRef");
        auto *ball = mod->get_curBall();
        if (!camRef || !ball || !ball->GetName() || !mod->m_curSector)
            return;
        auto type = ball_name_to_id.find(ball->GetName());
        if (type == ball_name_to_id.end()) {
            bml->SendIngameMessage("Cannot save an NSpawn point for this ball type.");
            return;
        }
        matrix = camRef->GetWorldMatrix();
        for (int i = 0; i < 4; i++) {
            std::swap(matrix[0][i], matrix[2][i]);
            matrix[0][i] = -matrix[0][i];
        }
        //get spawn sector
        set_curSector(ScriptHelper::GetParamValue<int>(mod->m_curSector));
        //get spawn ball type
        ball_type = type->second;

        bml->SendIngameMessage(("Set NSpawn Point to (sector "
                                + std::to_string(get_curSector()) + ", position "
                                + std::to_string(matrix[3][0]) + ", "
                                + std::to_string(matrix[3][1]) + ", "
                                + std::to_string(matrix[3][2]) + ")").c_str());
        //get spawn level and is spawned
        ///
        set_map_filename_setlevel(mod->get_map_filename_curlevel());
        set_is_spawned(true);
    }
}

const std::vector<std::string> CommandNewSpawn::GetTabCompletion(IBML *bml, const std::vector<std::string> &args) {
    return {};
}
