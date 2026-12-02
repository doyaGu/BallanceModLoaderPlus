#include "SpiritTrail.h"

#include <BML/BML.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>

using namespace std::chrono_literals;

BML_DEFINE_MOD(SpiritTrail, {
    .Id = "SpiritTrail",
    .Name = "Spirit Trail",
    .Version = BML_VERSION,
    .Author = "Gamepiaynmo",
    .Description = "Play the historical best record as a translucent ball.",
    .MinimumLoaderVersion = BML_VERSION,
})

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

std::pair<char *, int> ReadDataFromFile(const char *filename) {
    uint8_t *bytes = nullptr;
    size_t size = 0;
    if (!filename || !BML_ReadBinaryFileUtf8(filename, &bytes, &size))
        return {nullptr, 0};
    std::unique_ptr<uint8_t, decltype(&BML_Free)> owned(bytes, BML_Free);
    if (size > INT_MAX)
        return {nullptr, 0};
    auto copy = std::make_unique<char[]>(size);
    if (size)
        std::memcpy(copy.get(), bytes, size);
    return {copy.release(), static_cast<int>(size)};
}

uint32_t ReadWord(const char *p) {
    const auto *b = reinterpret_cast<const unsigned char *>(p);
    return uint32_t(b[0]) | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24);
}
void WriteWord(char *p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
        p[i] = static_cast<char>(value >> (i * 8));
}
float ReadFloat(const char *p) { return std::bit_cast<float>(ReadWord(p)); }
void WriteFloat(char *p, float value) { WriteWord(p, std::bit_cast<uint32_t>(value)); }

std::string GetFileHash(const char *filename) {
    if (!filename)
        return "";
    auto data = ReadDataFromFile(filename);
    if (!data.first)
        return "";

    std::string res;
    int segm[] = {0, data.second / 4, data.second / 2, data.second * 3 / 4, data.second};
    for (int i = 0; i < 4; i++) {
        char hash[10];
        CKDWORD crc = CKComputeDataCRC(data.first + segm[i], segm[i + 1] - segm[i]);
        std::snprintf(hash, sizeof(hash), "%08x", static_cast<unsigned>(crc));
        res += hash;
    }

    delete[] data.first;
    return res;
}

std::pair<char *, int> UncompressDataFromFile(const char *filename) {
    auto [bytes, length] = ReadDataFromFile(filename);
    std::unique_ptr<char[]> owned(bytes);
    if (!bytes || length <= 4)
        return {nullptr, 0};
    const uint32_t size = ReadWord(bytes);
    if (size < 16 || size > INT_MAX)
        return {nullptr, 0};
    char *data = CKUnPackData(static_cast<int>(size), bytes + 4, length - 4);
    return {data, data ? static_cast<int>(size) : 0};
}

bool CompressDataToFile(const char *data, int size, const char *filename) {
    if (!data || size <= 0 || !filename)
        return false;
    int packedSize = 0;
    char *packed = CKPackData(const_cast<char *>(data), size, packedSize, 9);
    if (!packed || packedSize <= 0)
        return false;
    std::unique_ptr<char, void (*)(void *)> owned(packed, CKDeletePointer);
    std::vector<uint8_t> bytes(static_cast<size_t>(packedSize) + 4);
    WriteWord(reinterpret_cast<char *>(bytes.data()), static_cast<uint32_t>(size));
    std::memcpy(bytes.data() + 4, packed, packedSize);
    return BML_WriteBinaryFileUtf8(filename, bytes.data(), bytes.size()) != 0;
}
} // namespace

void SpiritTrail::OnUnload(const BML::Context &ctx) {
    StopPlaying(ctx);
    StopRecording();
    if (m_SaveRecord.joinable())
        m_SaveRecord.join();
}

void SpiritTrail::OnLoad(const BML::Context &ctx) {
    m_TrailsRoot = ctx.Resources().Directory(BML::Directory::Loader).Value() + "/Trails/";
    if (!BML_CreateFileTreeUtf8(m_TrailsRoot.c_str()))
        throw std::runtime_error("Cannot create Spirit Trail directory");

    auto cfg = ctx.Config();
    (void)cfg.SetCategoryComment("Misc", "Miscellaneous");
    m_Enabled = cfg.Bool("Misc", "Enable", false, "Enable Spirit Trail");
    m_HSSR = cfg.Bool("Misc", "HS_SR", false, "Play HS(No) or SR(Yes) record");
    m_DeathReset = cfg.Bool("Misc", "DeathReset", true, "Reset record on Death");

    auto events = ctx.Events();
    (void)events.OnLoadObject(
        [this](const BML::Context &c, const BML::Mod::LoadObjectEvent &event) {
            if (event.IsMap) {
                m_CurMap.assign(event.Filename);
                XString filepath = m_CurMap.c_str();
                BML::Engine::BorrowContext(c).Value()->GetPathManager()->ResolveFileName(
                    filepath, DATA_PATH_IDX);
                StopPlaying(c);
                m_RecordDir = m_TrailsRoot + GetFileHash(filepath.CStr()) + "/";
                if (!BML_CreateFileTreeUtf8(m_RecordDir.c_str()))
                    throw std::runtime_error("Cannot create map record directory");
            }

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
                    ball.obj = BML::Engine::ObjectRef<CK3dObject>(
                        BML::Engine::ReferenceObject(c, copied).Value());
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
                            ball.materials.emplace_back(
                                BML::Engine::ReferenceObject(c, mat).Value());
                            BML::Engine::SetIC(c, mat).Value();
                        }
                    }
                    m_DualBalls.push_back(std::move(ball));
                }
                c.Log().Info("Created Spirit Balls");
            }

            if (ResourceIs(event.Filename, "3D Entities\\Gameplay.nmo")) {
                m_Energy = BML::Engine::FindRef<CKDataArray>(c, "Energy").ValueOr({});
                m_CurLevel = BML::Engine::FindRef<CKDataArray>(c, "CurrentLevel").ValueOr({});
                m_IngameParam = BML::Engine::FindRef<CKDataArray>(c, "IngameParameter").ValueOr({});
            }
        });

    (void)events.OnStartLevel([this](const BML::Context &c) {
        m_CurSector = 1;
        PreparePlaying();
        PrepareRecording(c);
    });
    (void)events.OnBallNavActive([this](const BML::Context &c) {
        StartPlaying(c);
        StartRecording(c);
    });
    (void)events.OnPauseLevel([this] {
        PausePlaying();
        PauseRecording();
        m_SRActivated = false;
    });
    (void)events.OnUnpauseLevel([this] {
        UnpausePlaying();
        UnpauseRecording();
        m_SRActivated = true;
    });
    (void)events.OnCounterActive([this] { m_SRActivated = true; });
    (void)events.OnCounterInactive([this] { m_SRActivated = false; });

    auto stopAll = [this](const BML::Context &c) {
        StopPlaying(c);
        StopRecording();
    };
    (void)events.OnPostResetLevel(stopAll);
    (void)events.OnPostExitLevel(stopAll);

    (void)events.OnBallOff([this](const BML::Context &c) {
        auto *energy = BML::Engine::Borrow(c, m_Energy).ValueOr(nullptr);
        if (!energy)
            return;
        int lifes = 0;
        energy->GetElementValue(0, 1, &lifes);
        if (m_DeathReset.Get() || lifes <= 0) {
            (void)c.Timers().After(1000ms, [this, lifes](const BML::Context &tc) {
                StopPlaying(tc);
                StopRecording();
                if (lifes > 0) {
                    PreparePlaying();
                    PrepareRecording(tc);
                }
            });
        }
    });

    (void)events.OnLevelFinish([this](const BML::Context &c) { EndRecording(c); });
    (void)events.OnPostNextLevel([this](const BML::Context &c) { StopPlaying(c); });
    (void)events.OnPreCheckpointReached([this](const BML::Context &c) {
        StopPlaying(c);
        EndRecording(c);
        m_CurSector = GetCurrentSector(c) + 1;
        PreparePlaying();
        PrepareRecording(c);
    });
    (void)events.OnPostCheckpointReached([this](const BML::Context &c) {
        StartPlaying(c);
        StartRecording(c);
    });
}

void SpiritTrail::OnProcess(const BML::Context &ctx) {
    auto engine = BML::Engine::BorrowContext(ctx);
    if (!engine)
        return;

    if (m_SRActivated)
        m_SRTimer += engine.Value()->GetTimeManager()->GetLastDeltaTime();

    auto *curLevel = BML::Engine::Borrow(ctx, m_CurLevel).ValueOr(nullptr);
    const float delta = 1000.0f / TICK_SPEED;
    if (m_IsRecording && !m_RecordPaused && curLevel) {
        m_RecordTimer += engine.Value()->GetTimeManager()->GetLastDeltaTime();
        m_RecordTimer = (std::min)(m_RecordTimer, 1000.0f);

        while (m_RecordTimer > 0) {
            m_RecordTimer -= delta;

            int curBall = GetCurrentBall(ctx);
            if (curBall != static_cast<int>(m_CurBall))
                m_Record.trafo.emplace_back(static_cast<int>(m_Record.states.size()), curBall);
            m_CurBall = static_cast<size_t>(curBall);

            auto *ball = static_cast<CK3dObject *>(curLevel->GetElementObject(0, 1));
            if (ball) {
                Record::State state;
                ball->GetPosition(&state.pos);
                ball->GetQuaternion(&state.rot);
                m_Record.states.push_back(state);
            }
        }

        if (ctx.Gameplay().CheatEnabled().ValueOr(false)) {
            StopRecording();
        }

        if (GetSRScore() > 1000 * 3600) {
            ctx.Log().Info("Record is longer than 1 hour, stop recording");
            StopRecording();
        }
    }

    if (m_IsPlaying && !m_PlayPaused && curLevel) {
        m_PlayTimer += engine.Value()->GetTimeManager()->GetLastDeltaTime();
        m_PlayTimer = std::min(m_PlayTimer, 1000.0f);

        while (m_PlayTimer > 0) {
            m_PlayTimer -= delta;
            m_PlayFrame++;

            auto &trafos = m_Play[m_PlayHSSR].trafo;
            if (m_PlayTrafo < trafos.size()) {
                auto &trafo = trafos[m_PlayTrafo];
                if (m_PlayFrame == static_cast<size_t>(trafo.first)) {
                    SetCurrentBall(ctx, trafo.second);
                    m_PlayTrafo++;
                }
            }
        }

        auto &states = m_Play[m_PlayHSSR].states;
        if (!states.empty() && m_PlayFrame < states.size() - 1) {
            if (m_PlayBall < m_DualBalls.size()) {
                CKObject *playerBall = curLevel->GetElementObject(0, 1);
                CK3dObject *ball = BML::Engine::Borrow(ctx, m_DualBalls[m_PlayBall].obj).ValueOr(nullptr);
                if (ball && playerBall) {
                    ball->Show(playerBall->IsVisible() ? CKSHOW : CKHIDE);

                    float portion = (m_PlayTimer / delta + 1);
                    Record::State &cur = states[m_PlayFrame], &next = states[m_PlayFrame + 1];
                    VxVector position = (next.pos - cur.pos) * portion + cur.pos;
                    VxQuaternion rotation = Slerp(portion, cur.rot, next.rot);
                    ball->SetPosition(&position);
                    ball->SetQuaternion(&rotation);
                }
            }
        } else {
            StopPlaying(ctx);
        }
    }
}

int SpiritTrail::GetHSScore(const BML::Context &ctx) {
    int points = 0, lifes = 0;
    if (auto *energy = BML::Engine::Borrow(ctx, m_Energy).ValueOr(nullptr)) {
        energy->GetElementValue(0, 0, &points);
        energy->GetElementValue(0, 1, &lifes);
    }
    return points + lifes * 200;
}

int SpiritTrail::GetCurrentBall(const BML::Context &ctx) {
    auto *curLevel = BML::Engine::Borrow(ctx, m_CurLevel).ValueOr(nullptr);
    CKObject *ball = curLevel ? curLevel->GetElementObject(0, 1) : nullptr;
    if (ball && ball->GetName()) {
        std::string_view ballName = ball->GetName();
        for (size_t i = 0; i < m_DualBalls.size(); i++) {
            if (m_DualBalls[i].name == ballName)
                return static_cast<int>(i);
        }
    }
    return 0;
}

int SpiritTrail::GetCurrentSector(const BML::Context &ctx) {
    int res = 0;
    if (auto *ingameParam = BML::Engine::Borrow(ctx, m_IngameParam).ValueOr(nullptr))
        ingameParam->GetElementValue(0, 1, &res);
    return res;
}

void SpiritTrail::SetCurrentBall(const BML::Context &ctx, int curBall) {
    m_PlayBall = static_cast<size_t>(curBall);
    for (auto &ball : m_DualBalls) {
        if (auto *ptr = BML::Engine::Borrow(ctx, ball.obj).ValueOr(nullptr))
            ptr->Show(CKHIDE);
    }
    if (m_PlayBall < m_DualBalls.size()) {
        if (auto *ptr = BML::Engine::Borrow(ctx, m_DualBalls[m_PlayBall].obj).ValueOr(nullptr))
            ptr->Show();
    }
}

void SpiritTrail::PreparePlaying() {
    if (!m_IsPlaying && m_Enabled.Get() && !m_WaitPlaying) {
        m_WaitPlaying = true;

        m_PlayHSSR = m_HSSR.Get();
        const std::string paths[2] = {m_RecordDir + "hs" + std::to_string(m_CurSector) + ".rec",
                                      m_RecordDir + "sr" + std::to_string(m_CurSector) + ".rec"};
        const auto ballCount = m_DualBalls.size();
        const bool selected = m_PlayHSSR;
        m_LoadPlay = std::jthread([this, paths, ballCount, selected] {
            for (int i = 0; i < 2; ++i) {
                m_Play[i] = {};
                try {
                    auto [data, length] = UncompressDataFromFile(paths[i].c_str());
                    std::unique_ptr<char, void (*)(void *)> owned(data, CKDeletePointer);
                    if (!data || length < 16)
                        continue;
                    const uint32_t states = ReadWord(data + 8), transforms = ReadWord(data + 12);
                    if (uint64_t(states) * 28 + uint64_t(transforms) * 8 + 16 != uint64_t(length) ||
                        !states || !transforms || !std::isfinite(ReadFloat(data + 4)))
                        continue;
                    Record record;
                    record.hsscore = std::bit_cast<int32_t>(ReadWord(data));
                    record.srscore = ReadFloat(data + 4);
                    if (bool(i) == selected) {
                        record.states.resize(states);
                        const char *p = data + 16;
                        for (auto &state : record.states) {
                            state.pos = VxVector(ReadFloat(p), ReadFloat(p + 4), ReadFloat(p + 8));
                            state.rot = VxQuaternion(ReadFloat(p + 12), ReadFloat(p + 16),
                                                     ReadFloat(p + 20), ReadFloat(p + 24));
                            p += 28;
                        }
                        record.trafo.reserve(transforms);
                        for (uint32_t j = 0; j < transforms; ++j, p += 8) {
                            const uint32_t frame = ReadWord(p), ball = ReadWord(p + 4);
                            if (frame >= states || ball >= ballCount)
                                throw std::runtime_error("Invalid record transform");
                            record.trafo.emplace_back(static_cast<int>(frame),
                                                      static_cast<int>(ball));
                        }
                    }
                    m_Play[i] = std::move(record);
                } catch (...) {
                    m_Play[i] = {};
                }
            }
        });
    }
}

void SpiritTrail::StartPlaying(const BML::Context &ctx) {
    if (!m_IsPlaying && m_Enabled.Get() && m_WaitPlaying) {
        m_WaitPlaying = false;

        if (m_LoadPlay.joinable())
            m_LoadPlay.join();

        if (m_Play[m_PlayHSSR].hsscore > INT_MIN && !m_Play[m_PlayHSSR].states.empty() &&
            !m_Play[m_PlayHSSR].trafo.empty()) {
            m_IsPlaying = true;
            m_PlayPaused = false;
            m_PlayTimer = -1000.0f / TICK_SPEED;
            m_PlayFrame = 0;
            m_PlayTrafo = 1;
            SetCurrentBall(ctx, m_Play[m_PlayHSSR].trafo[0].second);
        }
    }
}

void SpiritTrail::PausePlaying() { m_PlayPaused = true; }

void SpiritTrail::UnpausePlaying() { m_PlayPaused = false; }

void SpiritTrail::StopPlaying(const BML::Context &ctx) {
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

        for (auto &ball : m_DualBalls) {
            if (auto *ptr = BML::Engine::Borrow(ctx, ball.obj).ValueOr(nullptr))
                ptr->Show(CKHIDE);
        }
    }
}

void SpiritTrail::PrepareRecording(const BML::Context &ctx) {
    if (!m_IsRecording && !ctx.Gameplay().CheatEnabled().ValueOr(false) && m_Enabled.Get() &&
        !m_WaitRecording) {
        m_WaitRecording = true;
    }
}

void SpiritTrail::StartRecording(const BML::Context &ctx) {
    if (!m_IsRecording && !ctx.Gameplay().CheatEnabled().ValueOr(false) && m_Enabled.Get() &&
        m_WaitRecording) {
        m_WaitRecording = false;
        m_IsRecording = true;
        m_RecordPaused = false;

        m_StartHS = GetHSScore(ctx);
        m_RecordTimer = 0;
        m_SRTimer = 0;
        m_CurBall = static_cast<size_t>(GetCurrentBall(ctx));
        m_Record.trafo.emplace_back(0, static_cast<int>(m_CurBall));
    }
}

void SpiritTrail::PauseRecording() { m_RecordPaused = true; }

void SpiritTrail::UnpauseRecording() { m_RecordPaused = false; }

void SpiritTrail::StopRecording() {
    if (m_IsRecording) {
        m_IsRecording = false;
        m_Record.trafo.clear();
        m_Record.trafo.shrink_to_fit();
        m_Record.states.clear();
        m_Record.states.shrink_to_fit();
    }
}

void SpiritTrail::EndRecording(const BML::Context &ctx) {
    if (m_IsRecording) {
        m_Record.hsscore = GetHSScore(ctx) - m_StartHS;
        m_Record.srscore = GetSRScore();

        bool savehs = m_Record.hsscore > m_Play[0].hsscore,
             savesr = m_Record.srscore < m_Play[1].srscore;
        if (savehs || savesr) {
            const uint64_t bytes =
                16 + uint64_t(m_Record.states.size()) * 28 + uint64_t(m_Record.trafo.size()) * 8;
            if (bytes > INT_MAX)
                throw std::runtime_error("Spirit Trail record exceeds the format capacity");
            std::vector<char> buffer(static_cast<size_t>(bytes));
            WriteWord(buffer.data(), static_cast<uint32_t>(m_Record.hsscore));
            WriteFloat(buffer.data() + 4, m_Record.srscore);
            WriteWord(buffer.data() + 8, static_cast<uint32_t>(m_Record.states.size()));
            WriteWord(buffer.data() + 12, static_cast<uint32_t>(m_Record.trafo.size()));
            char *p = buffer.data() + 16;
            for (const auto &state : m_Record.states) {
                WriteFloat(p, state.pos.x);
                WriteFloat(p + 4, state.pos.y);
                WriteFloat(p + 8, state.pos.z);
                WriteFloat(p + 12, state.rot.x);
                WriteFloat(p + 16, state.rot.y);
                WriteFloat(p + 20, state.rot.z);
                WriteFloat(p + 24, state.rot.w);
                p += 28;
            }
            for (const auto &[frame, ball] : m_Record.trafo) {
                WriteWord(p, static_cast<uint32_t>(frame));
                WriteWord(p + 4, static_cast<uint32_t>(ball));
                p += 8;
            }
            const auto hspath = m_RecordDir + "hs" + std::to_string(m_CurSector) + ".rec";
            const auto srpath = m_RecordDir + "sr" + std::to_string(m_CurSector) + ".rec";
            if (m_SaveRecord.joinable())
                m_SaveRecord.join();
            m_SaveRecord =
                std::jthread([savehs, savesr, hspath, srpath, buffer = std::move(buffer)] {
                    try {
                        if (savehs) {
                            if (CompressDataToFile(buffer.data(), static_cast<int>(buffer.size()),
                                                   hspath.c_str()) &&
                                savesr)
                                BML_CopyFileUtf8(hspath.c_str(), srpath.c_str());
                        } else
                            CompressDataToFile(buffer.data(), static_cast<int>(buffer.size()),
                                               srpath.c_str());
                    } catch (...) {
                    }
                });

            if (savehs)
                ctx.Log().Info("HS of sector " + std::to_string(m_CurSector) + " has updated");
            if (savesr)
                ctx.Log().Info("SR of sector " + std::to_string(m_CurSector) + " has updated");
        }

        StopRecording();
    }
}
