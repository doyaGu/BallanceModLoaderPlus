#include <BML/BMLAll.h>
#include "PlayerProbe.h"

#include <cstdlib>
#include <cstring>
#include <string_view>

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
                if (test == "BallOff")
                    trail->OnBallOff();
                trail->OnPostResetLevel();
                trail->OnStartLevel();
                trail->OnBallNavActive();
            } else if (now - m_Start >= 1650) {
                trail->OnLevelFinish();
                ProbeReport::Pass("trail-finished");
            }
        } else if (auto *spawn = m_BML->FindMod("NewSpawn")) {
            Spawn(*spawn, test == "ToggleRecording");
        } else if (auto *debug = m_BML->FindMod("DebugUtilities")) {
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
    float m_Start = 0;
    bool m_Navigating = false;
};
} // namespace

BML_PLAYER_PROBE_EXPORTS()
BML_MOD_ENTRY(IMod *) BMLEntry(IBML *bml) { return new BundledRegressionTest(bml); }
BML_MOD_ENTRY(void) BMLExit(IMod *mod) { delete mod; }
