#pragma once

#include <BML/Engine.hpp>
#include <BML/Mod.hpp>

#include <climits>
#include <cfloat>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#define TICK_SPEED 8

class SpiritTrail final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;
    void OnUnload(const BML::Context &ctx) override;
    void OnProcess(const BML::Context &ctx) override;

private:
    int GetHSScore(const BML::Context &ctx);
    float GetSRScore() const { return m_SRTimer; }
    int GetCurrentBall(const BML::Context &ctx);
    int GetCurrentSector(const BML::Context &ctx);

    void SetCurrentBall(const BML::Context &ctx, int curBall);

    void PreparePlaying();
    void StartPlaying(const BML::Context &ctx);
    void PausePlaying();
    void UnpausePlaying();
    void StopPlaying(const BML::Context &ctx);

    void PrepareRecording(const BML::Context &ctx);
    void StartRecording(const BML::Context &ctx);
    void PauseRecording();
    void UnpauseRecording();
    void StopRecording();
    void EndRecording(const BML::Context &ctx);

    std::string m_CurMap;
    std::string m_RecordDir;
    int m_CurSector = 0;

    bool m_WaitRecording = false;
    bool m_IsRecording = false;
    int m_StartHS = 0;
    float m_RecordTimer = 0;
    size_t m_CurBall = 0;
    bool m_RecordPaused = false;

    bool m_WaitPlaying = false;
    bool m_IsPlaying = false;
    float m_PlayTimer = 0;
    size_t m_PlayBall = 0;
    bool m_PlayHSSR = false;
    size_t m_PlayFrame = 0;
    size_t m_PlayTrafo = 0;
    bool m_PlayPaused = false;

    struct Record {
        int hsscore = INT_MIN;
        float srscore = FLT_MAX;

        struct State {
            VxVector pos;
            VxQuaternion rot;
        };

        std::vector<State> states;
        std::vector<std::pair<int, int>> trafo;
    };
    Record m_Record, m_Play[2];
    std::jthread m_LoadPlay;
    std::jthread m_SaveRecord;
    std::string m_TrailsRoot;

    BML::Config::Bool m_Enabled;
    BML::Config::Bool m_HSSR;
    BML::Config::Bool m_DeathReset;

    struct SpiritBall {
        std::string name;
        BML::Engine::ObjectRef<CK3dObject> obj;
        std::vector<BML::Engine::ObjectRef<CKMaterial>> materials;
    };
    std::vector<SpiritBall> m_DualBalls;

    BML::Engine::ObjectRef<CKDataArray> m_Energy;
    BML::Engine::ObjectRef<CKDataArray> m_CurLevel;
    BML::Engine::ObjectRef<CKDataArray> m_IngameParam;
    float m_SRTimer = 0;
    bool m_SRActivated = false;
};
