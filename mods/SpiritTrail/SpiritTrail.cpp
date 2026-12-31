#include "SpiritTrail.h"

#include <memory>
#include <stdio.h>
#include "RecordFile.h"
#define NOMINMAX
#include <Windows.h>

IMod *BMLEntry(IBML *bml) {
    return new SpiritTrail(bml);
}

void BMLExit(IMod *mod) {
    delete mod;
}

namespace {
std::wstring WideFromCodePage(UINT codePage, DWORD flags, const char *text) {
    if (!text || !*text)
        return {};
    const int needed = ::MultiByteToWideChar(codePage, flags, text, -1, nullptr, 0);
    if (needed <= 1)
        return {};
    std::wstring wide(static_cast<size_t>(needed - 1), L'\0');
    if (::MultiByteToWideChar(codePage, flags, text, -1, wide.data(), needed) != needed)
        return {};
    return wide;
}

bool ExistingRegularFileW(const std::wstring &path) {
    if (path.empty())
        return false;
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring ResolveMapPathW(IBML *bml, const char *filename) {
    if (!filename || !*filename)
        return {};
    if (std::wstring utf8 = WideFromCodePage(CP_UTF8, MB_ERR_INVALID_CHARS, filename);
        ExistingRegularFileW(utf8)) {
        return utf8;
    }
    XString resolved = filename;
    if (bml && bml->GetPathManager())
        bml->GetPathManager()->ResolveFileName(resolved, DATA_PATH_IDX);
    if (std::wstring utf8 = WideFromCodePage(CP_UTF8, MB_ERR_INVALID_CHARS, resolved.CStr());
        ExistingRegularFileW(utf8)) {
        return utf8;
    }
    if (std::wstring acp = WideFromCodePage(CP_ACP, 0, resolved.CStr());
        ExistingRegularFileW(acp)) {
        return acp;
    }
    return {};
}
} // namespace

std::pair<char *, int> ReadDataFromFileW(const std::wstring &filename) {
    if (filename.empty())
        return {nullptr, 0};
    FILE *fp = _wfopen(filename.c_str(), L"rb");
    if (!fp)
        return {nullptr, 0};

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return {nullptr, 0};
    }
    const long size = ftell(fp);
    if (size <= 0 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return {nullptr, 0};
    }

    std::unique_ptr<char[]> buffer(new (std::nothrow) char[static_cast<size_t>(size)]);
    if (!buffer || fread(buffer.get(), 1, static_cast<size_t>(size), fp) != static_cast<size_t>(size)) {
        fclose(fp);
        return {nullptr, 0};
    }
    fclose(fp);

    return {buffer.release(), static_cast<int>(size)};
}

std::string GetFileHashW(const std::wstring &filename) {
    auto data = ReadDataFromFileW(filename);
    if (!data.first)
        return "";

    std::string res;
    int segm[] = {0, data.second / 4, data.second / 2, data.second * 3 / 4, data.second};
    for (int i = 0; i < 4; i++) {
        char hash[10];
        CKDWORD crc = CKComputeDataCRC(data.first + segm[i], segm[i + 1] - segm[i]);
        sprintf(hash, "%08lx", crc);
        res += hash;
    }

    delete[] data.first;
    return res;
}

static bool PublishRecord(const std::string &path, const char *temp, const std::vector<unsigned char> &original) {
    // Exclusive ownership, not the presence of a stale file, serializes publication.
    HANDLE lock = CreateFileA((path + ".lock").c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (lock == INVALID_HANDLE_VALUE)
        return false;
    const std::unique_ptr<void, decltype(&CloseHandle)> guard(lock, CloseHandle);
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_DISPOSITION_INFO remove{TRUE};
    if (!GetFileInformationByHandle(lock, &info) || info.nFileSizeHigh || info.nFileSizeLow ||
        info.nNumberOfLinks != 1 || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !SetFileInformationByHandle(lock, FileDispositionInfo, &remove, sizeof(remove)))
        return false;

    if (original.empty())
        return MoveFileExA(temp, path.c_str(), 0) != FALSE;

    std::ifstream current(path, std::ios::binary);
    const bool unchanged = Trail::Matches(current, original);
    current.close();
    return unchanged && MoveFileExA(temp, path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

static bool SaveRecord(const std::string &path, int size, const std::vector<unsigned char> &packed,
                       const std::vector<unsigned char> &original) {
    char temp[MAX_PATH];
    if (!GetTempFileNameA(path.substr(0, path.find_last_of('\\')).c_str(), "bml", 0, temp))
        return false;
    std::ofstream file(temp, std::ios::binary);
    file.write(reinterpret_cast<const char *>(&size), sizeof(size));
    file.write(reinterpret_cast<const char *>(packed.data()), packed.size());
    file.close();
    if (file.good() && PublishRecord(path, temp, original))
        return true;
    DeleteFileA(temp);
    return false;
}

void SpiritTrail::FinishSave() {
    if (m_SaveRecord.joinable()) {
        m_SaveRecord.join();
        if (!m_Saved)
            GetLogger()->Warn("Failed to save Spirit Trail recording");
    }
}

void SpiritTrail::OnUnload() {
    StopPlaying();
    StopRecording();
    FinishSave();
}

void SpiritTrail::OnLoad() {
    VxMakeDirectory("..\\ModLoader\\Trails\\");

    GetConfig()->SetCategoryComment("Misc", "Miscellaneous");
    m_Enabled = GetConfig()->GetProperty("Misc", "Enable");
    m_Enabled->SetComment("Enable Spirit Trail");
    m_Enabled->SetDefaultBoolean(false);

    m_HSSR = GetConfig()->GetProperty("Misc", "HS_SR");
    m_HSSR->SetComment("Play HS(No) or SR(Yes) record");
    m_HSSR->SetDefaultBoolean(false);

    m_DeathReset = GetConfig()->GetProperty("Misc", "DeathReset");
    m_DeathReset->SetComment("Reset record on Death");
    m_DeathReset->SetDefaultBoolean(true);
}

void SpiritTrail::OnLoadObject(const char *filename, CKBOOL isMap, const char *masterName, CK_CLASSID filterClass,
                               CKBOOL addToScene, CKBOOL reuseMeshes, CKBOOL reuseMaterials, CKBOOL dynamic,
                               XObjectArray *objArray, CKObject *masterObj) {
    if (isMap) {
        m_CurMap = filename ? filename : "";
        const std::string hash = GetFileHashW(ResolveMapPathW(m_BML, filename));
        if (hash.empty()) {
            m_RecordDir.clear();
            GetLogger()->Warn("Cannot compute Spirit Trail hash for map: %s", m_CurMap.c_str());
        } else {
            m_RecordDir = "..\\ModLoader\\Trails\\" + hash + "\\";
            VxMakeDirectory((CKSTRING) m_RecordDir.c_str());
        }
    }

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
            ball.obj = (CK3dObject *) m_BML->GetCKContext()->CopyObject(ball.obj, &dep, "_Spirit");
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
            m_DualBalls.push_back(ball);
        }
        GetLogger()->Info("Created Spirit Balls");
    }

    if (!strcmp(filename, "3D Entities\\Gameplay.nmo")) {
        m_Energy = m_BML->GetArrayByName("Energy");
        m_CurLevel = m_BML->GetArrayByName("CurrentLevel");
        m_IngameParam = m_BML->GetArrayByName("IngameParameter");
    }
}

void SpiritTrail::OnProcess() {
    if (m_SRActivated)
        m_SRTimer += m_BML->GetTimeManager()->GetLastDeltaTime();

    const float delta = 1000.0f / TICK_SPEED;
    if (m_IsRecording && !m_RecordPaused) {
        m_RecordTimer += m_BML->GetTimeManager()->GetLastDeltaTime();
        m_RecordTimer = (std::min)(m_RecordTimer, 1000.0f);

        while (m_RecordTimer > 0) {
            m_RecordTimer -= delta;

            int curBall = GetCurrentBall();
            if (curBall != m_CurBall)
                m_Record.trafo.emplace_back(m_Record.states.size(), curBall);
            m_CurBall = curBall;

            auto *ball = (CK3dObject *) m_CurLevel->GetElementObject(0, 1);
            if (ball) {
                Record::State state;
                ball->GetPosition(&state.pos);
                ball->GetQuaternion(&state.rot);
                m_Record.states.push_back(state);
            }
        }

        if (m_BML->IsCheatEnabled()) {
            StopRecording();
        }

        if (GetSRScore() > 1000 * 3600) {
            GetLogger()->Info("Record is longer than 1 hour, stop recording");
            StopRecording();
        }
    }

    if (m_IsPlaying && !m_PlayPaused) {
        m_PlayTimer += m_BML->GetTimeManager()->GetLastDeltaTime();
        m_PlayTimer = std::min(m_PlayTimer, 1000.0f);

        while (m_PlayTimer > 0) {
            m_PlayTimer -= delta;
            m_PlayFrame++;

            auto &trafos = m_Play[m_PlayHSSR].trafo;
            if (m_PlayTrafo < trafos.size()) {
                auto &trafo = trafos[m_PlayTrafo];
                if (m_PlayFrame == trafo.first) {
                    SetCurrentBall(trafo.second);
                    m_PlayTrafo++;
                }
            }
        }

        auto &states = m_Play[m_PlayHSSR].states;
        if (m_PlayFrame >= 0 && m_PlayFrame < states.size() - 1) {
            if (m_PlayBall >= 0 && m_PlayBall < m_DualBalls.size()) {
                CKObject *playerBall = m_CurLevel->GetElementObject(0, 1);
                CK3dObject *ball = m_DualBalls[m_PlayBall].obj;
                ball->Show(playerBall && playerBall->IsVisible() ? CKSHOW : CKHIDE);

                float portion = (m_PlayTimer / delta + 1);
                Record::State &cur = states[m_PlayFrame], &next = states[m_PlayFrame + 1];
                VxVector position = (next.pos - cur.pos) * portion + cur.pos;
                VxQuaternion rotation = Slerp(portion, cur.rot, next.rot);
                ball->SetPosition(&position);
                ball->SetQuaternion(&rotation);
            }
        } else {
            StopPlaying();
        }
    }
}

int SpiritTrail::GetHSScore() {
    int points, lifes;
    m_Energy->GetElementValue(0, 0, &points);
    m_Energy->GetElementValue(0, 1, &lifes);
    return points + lifes * 200;
}

int SpiritTrail::GetCurrentBall() {
    CKObject *ball = m_CurLevel->GetElementObject(0, 1);
    if (ball) {
        std::string ballName = ball->GetName();
        for (size_t i = 0; i < m_DualBalls.size(); i++) {
            if (m_DualBalls[i].name == ballName)
                return i;
        }
    }

    return 0;
}

int SpiritTrail::GetCurrentSector() {
    int res;
    m_IngameParam->GetElementValue(0, 1, &res);
    return res;
}

void SpiritTrail::SetCurrentBall(int curBall) {
    m_PlayBall = curBall;
    for (auto &ball: m_DualBalls)
        ball.obj->Show(CKHIDE);
    if (m_PlayBall >= 0 && m_PlayBall < m_DualBalls.size())
        m_DualBalls[m_PlayBall].obj->Show();
}

void SpiritTrail::PreparePlaying() {
    if (!m_IsPlaying && m_Enabled->GetBoolean() && !m_WaitPlaying && !m_RecordDir.empty()) {
        m_WaitPlaying = true;

        if (m_SavingSector == m_CurSector)
            FinishSave();
        const std::string recfile[2] = {m_RecordDir + "hs" + std::to_string(m_CurSector) + ".rec",
                                        m_RecordDir + "sr" + std::to_string(m_CurSector) + ".rec"};
        m_PlayHSSR = m_HSSR->GetBoolean();
        m_LoadPlay = std::jthread([this, recfile, selected = m_PlayHSSR, balls = m_DualBalls.size()] {
            static_assert(sizeof(Record::State) == 28 && sizeof(std::pair<int, int>) == 8);
            for (int i = 0; i < 2; i++) {
                auto &record = m_Play[i];
                record = {};
                try {
                    if (GetFileAttributesA(recfile[i].c_str()) == INVALID_FILE_ATTRIBUTES) {
                        if (GetLastError() == ERROR_FILE_NOT_FOUND)
                            record.status = Record::Status::Missing;
                        continue;
                    }
                    std::ifstream file(recfile[i], std::ios::binary);
                    std::vector<unsigned char> bytes, original;
                    Trail::Header h;
                    if (!Trail::Read(file, bytes, &original) || !Trail::Validate(bytes, balls, h))
                        continue;
                    if (bool(i) == selected) {
                        record.states.resize(h.poses);
                        auto *p = bytes.data() + sizeof(h);
                        memcpy(record.states.data(), p, h.poses * sizeof(Record::State));
                        record.trafo.resize(h.changes);
                        p += h.poses * sizeof(Record::State);
                        for (auto &change : record.trafo) {
                            memcpy(&change.first, p, 4);
                            memcpy(&change.second, p + 4, 4);
                            p += 8;
                        }
                    }
                    record.hsscore = h.hs;
                    record.srscore = h.sr;
                    record.original = std::move(original);
                    record.status = Record::Status::Ready;
                } catch (const std::exception &) {
                    record = {};
                }
            }
        });
    }
}

void SpiritTrail::StartPlaying() {
    if (!m_IsPlaying && m_Enabled->GetBoolean() && m_WaitPlaying) {
        m_WaitPlaying = false;

        if (m_LoadPlay.joinable())
            m_LoadPlay.join();

        for (int i = 0; i < 2; ++i)
            if (m_Play[i].status == Record::Status::Unreadable)
                GetLogger()->Warn("Ignoring invalid %s trail for sector %d", i ? "SR" : "HS", m_CurSector);
        if (!m_Play[m_PlayHSSR].states.empty() && !m_Play[m_PlayHSSR].trafo.empty()) {
            m_IsPlaying = true;
            m_PlayPaused = false;
            m_PlayTimer = -1000.0f / TICK_SPEED;
            m_PlayFrame = 0;
            m_PlayTrafo = 1;
            SetCurrentBall(m_Play[m_PlayHSSR].trafo[0].second);
        }
    }
}

void SpiritTrail::PausePlaying() {
    m_PlayPaused = true;
}

void SpiritTrail::UnpausePlaying() {
    m_PlayPaused = false;
}

void SpiritTrail::StopPlaying() {
    if (m_LoadPlay.joinable())
        m_LoadPlay.join();
    m_WaitPlaying = false;
    if (m_IsPlaying) {
        m_IsPlaying = false;
        for (int i = 0; i < 2; i++) {
            m_Play[i].states.clear();
            m_Play[i].states.shrink_to_fit();
            m_Play[i].trafo.clear();
            m_Play[i].trafo.shrink_to_fit();
        }

        for (auto &ball: m_DualBalls)
            ball.obj->Show(CKHIDE);
    }
}

void SpiritTrail::PrepareRecording() {
    if (!m_IsRecording && !m_BML->IsCheatEnabled() && m_Enabled->GetBoolean() && !m_WaitRecording && !m_RecordDir.empty()) {
        m_WaitRecording = true;
    }
}

void SpiritTrail::StartRecording() {
    if (!m_IsRecording && !m_BML->IsCheatEnabled() && m_Enabled->GetBoolean() && m_WaitRecording) {
        m_WaitRecording = false;
        m_IsRecording = true;
        m_RecordPaused = false;

        m_StartHS = GetHSScore();
        m_RecordTimer = 0;
        m_SRTimer = 0;
        m_CurBall = GetCurrentBall();
        m_Record.trafo.emplace_back(0, m_CurBall);
    }
}

void SpiritTrail::PauseRecording() {
    m_RecordPaused = true;
}

void SpiritTrail::UnpauseRecording() {
    m_RecordPaused = false;
}

void SpiritTrail::StopRecording() {
    ++m_DeathTimer; // A pending death reset belongs to the old run.
    m_WaitRecording = false;
    if (m_IsRecording) {
        m_IsRecording = false;
        m_Record.trafo.clear();
        m_Record.trafo.shrink_to_fit();
        m_Record.states.clear();
        m_Record.states.shrink_to_fit();
    }
}

void SpiritTrail::EndRecording() {
    if (m_IsRecording) {
        if (m_LoadPlay.joinable())
            m_LoadPlay.join();
        m_Record.hsscore = GetHSScore() - m_StartHS;
        m_Record.srscore = GetSRScore();

        // Playback may already have stopped. Keep each file's read status until the next load.
        const auto hsStatus = m_Play[0].status, srStatus = m_Play[1].status;
        const bool savehs = hsStatus == Record::Status::Missing ||
            (hsStatus == Record::Status::Ready && m_Record.hsscore > m_Play[0].hsscore);
        const bool savesr = srStatus == Record::Status::Missing ||
            (srStatus == Record::Status::Ready && m_Record.srscore < m_Play[1].srscore);
        if ((savehs || savesr) && !m_Record.states.empty() && !m_Record.trafo.empty()) {
            int ssize = sizeof(Record::State) * m_Record.states.size();
            int tsize = sizeof(std::pair<int, int>) * m_Record.trafo.size();
            int size = 16 + ssize + tsize;

            std::vector<char> buffer(size);
            Trail::Header header{m_Record.hsscore, m_Record.srscore,
                                 static_cast<uint32_t>(m_Record.states.size()),
                                 static_cast<uint32_t>(m_Record.trafo.size())};
            memcpy(buffer.data(), &header, sizeof(header));
            memcpy(buffer.data() + 16, m_Record.states.data(), ssize);
            memcpy(buffer.data() + 16 + ssize, m_Record.trafo.data(), tsize);

            std::string hspath = m_RecordDir + "hs" + std::to_string(m_CurSector) + ".rec",
                srpath = m_RecordDir + "sr" + std::to_string(m_CurSector) + ".rec";

            FinishSave();
            m_SavingSector = m_CurSector;
            m_SaveRecord = std::jthread([this, savehs, savesr, hspath, srpath, size,
                                         hsOriginal = std::move(m_Play[0].original),
                                         srOriginal = std::move(m_Play[1].original),
                                         buffer = std::move(buffer)] {
                m_Saved = false;
                try {
                    std::vector<unsigned char> packed;
                    if (!Trail::Compress(buffer.data(), size, packed))
                        return;
                    const bool hs = !savehs || SaveRecord(hspath, size, packed, hsOriginal);
                    const bool sr = !savesr || SaveRecord(srpath, size, packed, srOriginal);
                    m_Saved = hs && sr;
                } catch (const std::exception &) {
                    // FinishSave reports failure on the game thread.
                }
            });
        }
    }
    // A checkpoint or finish retires the death timer even if cheats already stopped recording.
    StopRecording();
}
