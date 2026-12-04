#pragma once

#include <BML/Behavior.hpp>
#include <BML/Engine.hpp>
#include <BML/Mod.hpp>

#include <string>
#include <utility>
#include <vector>

#define TICK_SPEED 8

class NewSpawn final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override;
    void OnProcess(const BML::Context &ctx) override;

private:
    CK3dEntity *get_curBall(const BML::Context &ctx) const {
        auto *curLevel = BML::Engine::Borrow(ctx, m_curLevel).ValueOr(nullptr);
        return curLevel ? static_cast<CK3dEntity *>(curLevel->GetElementObject(0, 1)) : nullptr;
    }

    bool EnsureSession(const BML::Context &ctx);
    void OnEditScript_Gameplay_Ingame(const BML::Context &ctx, CKBehavior *script);
    void OnEditScript_Gameplay_Events(const BML::Context &ctx, CKBehavior *script);
    int GetCurrentBall(const BML::Context &ctx);
    void SetCurrentBall(const BML::Context &ctx, int curBall);

    void StopPlaying(const BML::Context &ctx);
    void StopRecording(bool save_data = false);

    void StartRecording(const BML::Context &ctx);
    void StartPlaying(const BML::Context &ctx);

    BML::Behavior::Session m_Behaviors;

    //[transport]
    bool init = false;
    bool Ball_Active = false;
    BML::Config::Bool prop_enabled;
    BML::Config::Bool reset_prop_enabled;
    BML::Config::Key prop_key;
    BML::Config::Bool reset_spirit_enabled;
    BML::Config::Key prop_key_record;

    VxMatrix m_SpawnMatrix{};
    std::uint64_t m_LevelGeneration = 0;
    int m_SpawnSector = 0;
    int m_SpawnBallType = 0;
    bool m_IsSpawned = false;
    std::string m_SpawnMapFilename;

    BML::Behavior::LiveNode m_dynamicPos;
    BML::Behavior::LiveNode m_phyNewBall;
    BML::Engine::ObjectRef<CKDataArray> m_curLevel;
    BML::Engine::ObjectRef<CKDataArray> m_checkpoints;
    BML::Engine::ObjectRef<CKDataArray> m_resetpoints;
    BML::Engine::ObjectRef<CKDataArray> m_ingameParam;
    BML::Behavior::LiveSlot m_curSector;

    //[transport] Ball type
    BML::Behavior::LiveSlot m_curTrafo;
    BML::Behavior::LiveNode m_setNewBall;

    //[transport] Map filename
    std::string map_filename_curlevel;

    //[spirit]
    bool m_isRecording = false;
    bool m_isPlaying = false;

    bool record_exist = false;
    bool record_save_enable = false;

    float m_recordTimer = {};
    float m_playTimer = {};
    float m_srtimer = {};

    struct SpiritBall {
        std::string name;
        BML::Engine::ObjectRef<CK3dObject> obj;
        std::vector<BML::Engine::ObjectRef<CKMaterial>> materials;
    };

    std::vector<SpiritBall> m_dualBalls;

    struct Record {
        struct State {
            VxVector pos;
            VxQuaternion rot;
        };

        std::vector<State> states;
        std::vector<std::pair<int, int>> trafo;
    };

    Record m_record = {};
    Record m_play = {};

    size_t m_playBall = {};
    size_t m_curBall = {};
    size_t m_playFrame = {};
    size_t m_playTrafo = {};
};
