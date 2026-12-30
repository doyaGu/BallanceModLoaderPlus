#include <BML/BMLAll.h>
#include <BML/UI.h>
#include <BML/Speedrun.h>
#include "PlayerProbe.h"
#include "GameplayInputDriver.h"

namespace {
using namespace BML::PlayerTest;

class BundledModsTest final : public IMod {
public:
    explicit BundledModsTest(IBML *bml) : IMod(bml) {}
    const char *GetID() override { return "BundledModsTest"; }
    const char *GetVersion() override { return "1.0.0"; }
    const char *GetName() override { return "Bundled Mods Test"; }
    const char *GetAuthor() override { return "BML"; }
    const char *GetDescription() override { return "Checks bundled Mods in Level 01"; }
    DECLARE_BML_VERSION;

    void OnLoad() override {
        ProbeReport::Reset();
        auto *input = static_cast<CKInputManager *>(m_BML->GetCKContext()->GetManagerByGuid(INPUT_MANAGER_GUID));
        if (!input || !m_Input.Attach(input, m_BML->GetInputManager()))
            ProbeReport::Fail("input");
    }

    void OnUnload() override { m_Input.Detach(); }

    void OnPostStartMenu() override {
        if (auto *segment = m_BML->FindMod("Segment")) {
            segment->OnCounterActive();
            segment->OnPauseLevel();
            segment->OnUnpauseLevel();
            segment->OnGameOver();
            m_EmptySession = true;
        }
    }

    void OnProcess() override {
        if (!ProbeReport::Started() || ProbeReport::Reported())
            return;
        auto *trail = m_BML->FindMod("SpiritTrail");
        auto *maps = m_BML->FindMod("MapScripts");
        if (!m_EmptySession || !maps || !trail || !m_BML->FindMod("NewSpawn") ||
            !m_BML->FindMod("DebugUtilities") || !m_BML->FindMod("BallSticky"))
            return ProbeReport::Fail("mods");
        if (++m_Frame == 1) {
            auto *game = m_BML->GetScriptByName("Gameplay_Ingame");
            auto *nav = game ? ScriptHelper::FindFirstBB(game, "Ball Navigation") : nullptr;
            int impulses = 0;
            if (nav)
                for (int i = 0; i < nav->GetSubBehaviorCount(); ++i)
                    if (nav->GetSubBehavior(i)->GetPrototypeGuid() == PHYSICS_RT_PHYSICSIMPULSE)
                        ++impulses;
            if (impulses < 8)
                return ProbeReport::Fail("sticky-forces");
            if (!MapCallback(*maps))
                return ProbeReport::Fail("map-callback");
            if (!TravelRoundTrip())
                return ProbeReport::Fail("travel");
            // Finish an actual recording, start a read, cancel it before playback,
            // and immediately reload the same sector.
            trail->OnLevelFinish();
            trail->OnPostResetLevel();
            trail->OnStartLevel();
            trail->OnPostResetLevel();
            trail->OnStartLevel();
            trail->OnBallNavActive();
            auto *level = m_BML->GetArrayByName("CurrentLevel");
            auto *ball = level ? level->GetElementObject(0, 1) : nullptr;
            if (!ball || !ball->GetName())
                return ProbeReport::Fail("missing-ball");
            m_BML->EnableCheat(true);
            m_BML->ExecuteCommand("nsp");
            std::string oldName(ball->GetName());
            ball->SetName("Test_Unregistered");
            m_BML->ExecuteCommand("nsp");
            ball->SetName(oldName.data());
            m_BML->ExecuteCommand("sector 2");
        } else if (m_Frame == 45) {
            auto *data = m_BML->GetArrayByName("IngameParameter");
            int sector = 0;
            if (!data || !data->GetElementValue(0, 1, &sector) || sector != 2)
                return ProbeReport::Fail("sector");
            // Test config binds Transport to Left. The rejected custom ball must
            // leave the original wood-ball spawn in sector 1 intact.
            m_Input.SetEnabled(true);
            m_Input.SetMask(GameplayKeyLeft);
        } else if (m_Frame == 47) {
            m_Input.SetMask(GameplayKeyNone);
        } else if (m_Frame == 90) {
            auto *data = m_BML->GetArrayByName("IngameParameter");
            auto *level = m_BML->GetArrayByName("CurrentLevel");
            auto *ball = level ? level->GetElementObject(0, 1) : nullptr;
            int sector = 0;
            if (!data || !data->GetElementValue(0, 1, &sector) || sector != 1 || !ball ||
                !ball->GetName() || std::strcmp(ball->GetName(), "Ball_Wood"))
                return ProbeReport::Fail("transport");
            m_Input.SetMask(GameplayKeyRight);
        } else if (m_Frame == 93) {
            auto *input = m_BML->GetInputManager();
            if (input->IsBlocked(CK_INPUT_DEVICE_KEYBOARD) != 1)
                return ProbeReport::Fail("summon-start");
            const auto other = input->AcquireBlock(InputHook::INPUT_BLOCK_KEYBOARD);
            m_BML->EnableCheat(false);
            const int remaining = input->IsBlocked(CK_INPUT_DEVICE_KEYBOARD);
            input->ReleaseBlock(other);
            if (!other || remaining != 1 || input->IsBlocked(CK_INPUT_DEVICE_KEYBOARD))
                return ProbeReport::Fail("summon-cancel");
            m_Input.SetMask(GameplayKeyNone);
        } else if (m_Frame == 96) {
            m_BML->EnableCheat(true);
            m_Input.SetMask(GameplayKeyRight);
        } else if (m_Frame == 99) {
            if (!m_BML->GetInputManager()->IsBlocked(CK_INPUT_DEVICE_KEYBOARD))
                return ProbeReport::Fail("summon-again");
            m_BML->FindMod("DebugUtilities")->OnPauseLevel();
            if (m_BML->GetInputManager()->IsBlocked(CK_INPUT_DEVICE_KEYBOARD))
                return ProbeReport::Fail("summon-pause");
            m_BML->FindMod("DebugUtilities")->OnUnpauseLevel();
            m_Input.SetMask(GameplayKeyNone);
        } else if (m_Frame == 103) {
            auto *ph = m_BML->GetArrayByName("PH");
            if (!ph)
                return ProbeReport::Fail("summon-ph");
            m_OriginalRows = ph->GetRowCount();
            m_Input.SetMask(GameplayKeyRight);
        } else if (m_Frame == 105) {
            m_Input.SetMask(GameplayKeyNone);
        } else if (m_Frame == 110) {
            auto *ph = m_BML->GetArrayByName("PH");
            if (!ph || ph->GetRowCount() != m_OriginalRows + 1 ||
                !ph->GetElementObject(m_OriginalRows, 3) ||
                m_BML->GetInputManager()->IsBlocked(CK_INPUT_DEVICE_KEYBOARD))
                return ProbeReport::Fail("summon-commit");
            // The probe calls the post-reset notification directly. Release
            // the physical body first as the game does during a level reset.
            ExecuteBB::Unphysicalize(static_cast<CK3dEntity *>(ph->GetElementObject(m_OriginalRows, 3)));
            m_BML->FindMod("DebugUtilities")->OnPostResetLevel();
            if (ph->GetRowCount() != m_OriginalRows)
                return ProbeReport::Fail("summon-reset");
            m_BML->EnableCheat(false);
            m_Input.SetEnabled(false);
            trail->OnPostResetLevel();
            trail->OnStartLevel();
            ProbeReport::Pass("sticky-travel-trail-spawn-sector");
        }
    }

private:
    bool MapCallback(IMod &maps) {
        auto *ck = m_BML->GetCKContext();
        auto *scene = ck->GetCurrentScene();
        auto *owner = static_cast<CKBeObject *>(ck->CreateObject(CKCID_BEOBJECT, "MapCallbackOwner"));
        auto *script = CKBehavior::Cast(ck->CreateObject(CKCID_BEHAVIOR, "BML_OnExtraPoint"));
        if (!owner || !script || !scene)
            return false;
        script->UseGraph();
        script->SetType(CKBEHAVIORTYPE_SCRIPT);
        if (owner->AddScript(script) != CK_OK)
            return false;
        scene->AddObjectToScene(owner);
        scene->DeActivate(script);
        maps.OnLoadObject("probe.nmo", TRUE, nullptr, CKCID_OBJECT, FALSE, FALSE, FALSE, FALSE,
                          nullptr, nullptr);
        maps.OnExtraPoint();
        const bool active = scene->IsObjectActive(script);
        scene->DeActivate(script);
        maps.OnPostExitLevel();
        maps.OnExtraPoint();
        const bool cleared = !scene->IsObjectActive(script);
        ck->DestroyObject(owner);
        return active && cleared;
    }

    bool TravelRoundTrip() {
        using namespace BML;
        auto *render = m_BML->GetRenderContext();
        auto *before = render->GetAttachedCamera();
        UI::HUDState saved{}, during{}, after{};
        if (UI::ReadHUDState(saved) || UI::SetHUDMode(UI::HUD_FPS))
            return false;
        const auto elapsed = m_BML->GetSRScore();
        m_BML->ExecuteCommand("travel");
        const bool entered = render->GetAttachedCamera() != before &&
            !UI::ReadHUDState(during) && during.Mode == UI::HUD_FPS;
        const int changed = UI::SetHUDMode(UI::HUD_TITLE | UI::HUD_SR);
        m_BML->ExecuteCommand("travel");
        const bool restored = render->GetAttachedCamera() == before &&
            !UI::ReadHUDState(after) && after.Mode == (UI::HUD_TITLE | UI::HUD_SR);
        return UI::SetHUDMode(saved.Mode) == BML_OK && entered && !changed && restored &&
               elapsed == m_BML->GetSRScore();
    }

    GameplayInputDriver m_Input;
    bool m_EmptySession = false;
    int m_Frame = 0;
    int m_OriginalRows = 0;
};
} // namespace

BML_PLAYER_PROBE_EXPORTS()
BML_MOD_ENTRY(IMod *) BMLEntry(IBML *bml) { return new BundledModsTest(bml); }
BML_MOD_ENTRY(void) BMLExit(IMod *mod) { delete mod; }
