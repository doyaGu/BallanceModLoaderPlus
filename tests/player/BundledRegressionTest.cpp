#include <BML/BMLAll.h>
#include "PlayerProbe.h"

#include <cstdlib>
#include <cstring>
#include <string_view>
#include <filesystem>

namespace {
using namespace BML::PlayerTest;

class BundledRegressionTest final : public IMod {
public:
    explicit BundledRegressionTest(IBML *bml) : IMod(bml) {}
    const char *GetID() override { return "BundledRegressionTest"; }
    const char *GetVersion() override { return "1.0.0"; }
    const char *GetName() override { return "Bundled Mod regressions"; }
    const char *GetAuthor() override { return "BML"; }
    const char *GetDescription() override { return "Check recording and delayed actions in Level 01"; }
    DECLARE_BML_VERSION;

    void OnLoad() override { ProbeReport::Reset(); }
    void OnBallNavActive() override { m_Navigating = true; }
    void OnBallNavInactive() override { m_Navigating = false; }

    void OnProcess() override {
        if (!ProbeReport::Started() || ProbeReport::Reported())
            return;
        const char *name = std::getenv("BML_BUNDLED_CASE");
        if (!name)
            return ProbeReport::Fail("missing-case");
        const std::string_view test(name);
        const float now = m_BML->GetTimeManager()->GetAbsoluteTime();
        if (++m_Frame == 1)
            m_Start = now;
        if (auto *trail = m_BML->FindMod("SpiritTrail")) {
            if (m_Frame == 1) {
                if (test.starts_with("Checkpoint")) {
                    m_BML->EnableCheat(true);
                    trail->OnProcess(); // End the recording before the death timer is armed.
                    if (test == "CheckpointDeath")
                        trail->OnBallOff();
                    m_BML->EnableCheat(false);
                    trail->OnPreCheckpointReached();
                    trail->OnPostCheckpointReached();
                } else {
                    if (test == "BallOff")
                        trail->OnBallOff();
                    trail->OnPostResetLevel();
                    trail->OnStartLevel();
                    trail->OnBallNavActive(); // Joins the reader before an external change.
                    if (test == "Updated" || test == "Appeared") {
                        namespace fs = std::filesystem;
                        const auto *target = std::getenv("BML_TRAIL_TARGET");
                        const auto *best = std::getenv("BML_TRAIL_BEST");
                        if (!target || !best)
                            return ProbeReport::Fail("missing-fixture");
                        for (const auto *name : {"hs1.rec", "sr1.rec"}) {
                            std::error_code ec;
                            if (!fs::copy_file(best, fs::path(target) / name, fs::copy_options::overwrite_existing, ec))
                                return ProbeReport::Fail("external-record");
                        }
                    }
                }
            } else if (now - m_Start >= 1650) {
                trail->OnLevelFinish();
                ProbeReport::Pass("trail-finished");
            }
        } else if (auto *spawn = m_BML->FindMod("NewSpawn")) {
            if (test.starts_with("Transport"))
                Transport(*spawn, test, now - m_Start);
            else if (test.starts_with("Ghost"))
                Ghost(*spawn, test, now - m_Start);
            else
                Spawn(*spawn, test == "ToggleRecording");
        } else if (auto *debug = m_BML->FindMod("DebugUtilities")) {
            if (test.starts_with("Nav"))
                InactiveNavigation(*debug, test == "NavCancel", now - m_Start);
            else
                ChangeBall(*debug, test == "CheatOff", now - m_Start);
        } else {
            ProbeReport::Fail("missing-mod");
        }
    }

private:
    // Deliver the key during this frame so cheat can be switched off before the timer runs.
    void Press(IMod &mod, CKKEYBOARD key) {
        auto *state = m_BML->GetInputManager()->oGetKeyboardState();
        const auto saved = state[key];
        state[key] = KS_PRESSED;
        mod.OnProcess();
        state[key] = saved;
    }

    void Spawn(IMod &spawn, bool toggle) {
        if (m_Frame == 1) {
            m_BML->EnableCheat(true);
            m_BML->ExecuteCommand("nsp");
        } else if (m_Frame == 10 || m_Frame == 90) {
            Press(spawn, CKKEY_C);
        } else if (m_Frame == 45 && toggle) {
            // Set the live property and allow normal change notification before pressing Record.
            auto getConfig = &BundledRegressionTest::GetConfig;
            (spawn.*getConfig)()->GetProperty("Main", "Spirit_Record")->SetBoolean(true);
        } else if (m_Frame == 55) {
            Press(spawn, CKKEY_V);
        } else if (m_Frame == 130) {
            ProbeReport::Pass("spawn-finished");
        }
    }

    void Transport(IMod &spawn, std::string_view test, float elapsed) {
        auto *level = m_BML->GetArrayByName("CurrentLevel");
        auto *ball = level ? level->GetElementObject(0, 1) : nullptr;
        if (!ball || !ball->GetName())
            return ProbeReport::Fail("missing-ball");
        constexpr std::string_view prefix = "TransportSector";
        const bool crossSector = test.starts_with(prefix);
        if (crossSector)
            test.remove_prefix(prefix.size());
        const bool finish = test.starts_with("Finish");
        const bool death = test.starts_with("Death");
        const bool normal = test == "TransportNormal" || test == "Normal";
        const bool disable = test.ends_with("Off") || test.ends_with("OffControl");
        auto sector = [&] {
            auto *data = m_BML->GetArrayByName("IngameParameter");
            int value = 0;
            return data && data->GetElementValue(0, 1, &value) ? value : 0;
        };
        if (m_Frame == 1) {
            auto *debug = m_BML->FindMod("DebugUtilities");
            if (!debug || std::strcmp(ball->GetName(), "Ball_Wood"))
                return ProbeReport::Fail("transport-setup");
            m_BML->EnableCheat(true);
            m_BML->ExecuteCommand("nsp");
            Press(*debug, CKKEY_P);
            if (!crossSector)
                ++m_Phase;
        } else if (m_Phase == 0 && elapsed >= 500) {
            m_BML->ExecuteCommand("sector 2");
            ++m_Phase;
        } else if (m_Phase == 1 && elapsed >= (crossSector ? 1300 : 1000)) {
            if (crossSector && sector() != 2)
                return ProbeReport::Fail("sector-setup");
            if (!m_Navigating || std::strcmp(ball->GetName(), "Ball_Stone"))
                return ProbeReport::Fail("not-stone");
            if (test == "TransportBefore")
                m_BML->EnableCheat(false);
            if (!test.ends_with("Control"))
                Press(spawn, CKKEY_C);
            if (finish)
                m_BML->ExecuteCommand("win");
            if (death)
                m_BML->ExecuteCommand("kill");
            if (test == "TransportAfter" || disable || test == "Cancelled")
                m_BML->EnableCheat(false);
            if (test == "Cancelled")
                m_BML->EnableCheat(true);
            ++m_Phase;
        } else if (m_Phase == 2 && elapsed >= (crossSector ? 1550 : 2150)) {
            if (crossSector && sector() != (normal ? 1 : 2))
                return ProbeReport::Fail("sector-outcome");
            if (m_Navigating != (!finish && !death) || m_BML->GetInputManager()->IsBlocked(CK_INPUT_DEVICE_KEYBOARD))
                return ProbeReport::Fail("transport-navigation");
            if (m_BML->IsCheatEnabled() != (crossSector ? !disable : normal) ||
                std::strcmp(ball->GetName(), normal ? "Ball_Wood" : "Ball_Stone"))
                return ProbeReport::Fail("transport-result");
            ProbeReport::Pass("transport-finished");
        }
    }

    void Ghost(IMod &spawn, std::string_view test, float elapsed) {
        auto *ghost = m_BML->Get3dObjectByName("Ball_Wood_Spirit");
        if (!ghost)
            return ProbeReport::Fail("missing-ghost");
        if (m_Frame == 1) {
            m_BML->EnableCheat(true);
            m_BML->ExecuteCommand("nsp");
        } else if (m_Phase == 0 && elapsed >= 120) {
            Press(spawn, CKKEY_C);
            ++m_Phase;
        } else if (m_Phase == 1 && elapsed >= 1650) {
            Press(spawn, CKKEY_V);
            ++m_Phase;
        } else if (m_Phase == 2 && elapsed >= 1850) {
            Press(spawn, CKKEY_C);
            ++m_Phase;
        } else if (m_Phase == 3 && elapsed >= 2300) {
            if (!ghost->IsVisible())
                return ProbeReport::Fail("ghost-not-shown");
            if (test == "GhostToggle") {
                auto getConfig = &BundledRegressionTest::GetConfig;
                (spawn.*getConfig)()->GetProperty("Main", "Spirit_Record")->SetBoolean(false);
            } else if (test == "GhostCheat") {
                m_BML->EnableCheat(false);
            }
            ++m_Phase;
        } else if (m_Phase == 4 && elapsed >= 4000) {
            if (ghost->IsVisible())
                return ProbeReport::Fail("ghost-still-visible");
            ProbeReport::Pass("ghost-hidden");
        }
    }

    void InactiveNavigation(IMod &debug, bool request, float elapsed) {
        if (m_Frame == 1) {
            m_BML->EnableCheat(true);
            auto *messages = m_BML->GetMessageManager();
            const auto off = messages->AddMessageType("BallNav deactivate");
            messages->SendMessageSingle(off, m_BML->GetGroupByName("All_Gameplay"));
            messages->SendMessageSingle(off, m_BML->GetGroupByName("All_Sound"));
        } else if (m_Phase == 0 && elapsed >= 150) {
            if (m_Navigating || !m_BML->IsPlaying())
                return ProbeReport::Fail("nav-not-inactive");
            if (request)
                Press(debug, CKKEY_P);
            m_BML->EnableCheat(false);
            ++m_Phase;
        } else if (m_Phase && elapsed >= 1250) {
            if (m_Navigating || m_BML->GetInputManager()->IsBlocked(CK_INPUT_DEVICE_KEYBOARD))
                return ProbeReport::Fail("nav-reactivated");
            ProbeReport::Pass("nav-still-off");
        }
    }

    void ChangeBall(IMod &debug, bool cancel, float elapsed) {
        auto *input = m_BML->GetInputManager();
        auto *level = m_BML->GetArrayByName("CurrentLevel");
        auto *ball = level ? level->GetElementObject(0, 1) : nullptr;
        if (!ball || !ball->GetName())
            return ProbeReport::Fail("missing-ball");
        if (m_Frame == 1) {
            if (std::strcmp(ball->GetName(), "Ball_Wood"))
                return ProbeReport::Fail("initial-ball");
            m_BML->EnableCheat(true);
            Press(debug, CKKEY_P);
            if (input->IsBlocked(CK_INPUT_DEVICE_KEYBOARD) != 1)
                return ProbeReport::Fail("change-not-queued");
            if (cancel) {
                const auto other = input->AcquireBlock(InputHook::INPUT_BLOCK_KEYBOARD);
                m_BML->EnableCheat(false);
                const int remaining = input->IsBlocked(CK_INPUT_DEVICE_KEYBOARD);
                input->ReleaseBlock(other);
                if (!other || remaining != 1 || input->IsBlocked(CK_INPUT_DEVICE_KEYBOARD))
                    return ProbeReport::Fail("change-block");
            }
        } else if (elapsed >= 1200) {
            if (input->IsBlocked(CK_INPUT_DEVICE_KEYBOARD) || !m_Navigating)
                return ProbeReport::Fail("change-navigation");
            if (m_BML->IsCheatEnabled() == cancel ||
                std::strcmp(ball->GetName(), cancel ? "Ball_Wood" : "Ball_Stone"))
                return ProbeReport::Fail("change-result");
            ProbeReport::Pass("change-finished");
        }
    }

    int m_Frame = 0;
    int m_Phase = 0;
    float m_Start = 0;
    bool m_Navigating = false;
};
} // namespace

BML_PLAYER_PROBE_EXPORTS()
BML_MOD_ENTRY(IMod *) BMLEntry(IBML *bml) { return new BundledRegressionTest(bml); }
BML_MOD_ENTRY(void) BMLExit(IMod *mod) { delete mod; }
