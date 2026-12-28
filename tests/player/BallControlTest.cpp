#include <BML/IBML.h>
#include <BML/IMod.h>
#include <BML/ILogger.h>

#include "GameplayInputDriver.h"
#include "PlayerProbe.h"

#include <cstring>
#include <string>

namespace {
using namespace BML::PlayerTest;

// Load before DualBallControl so the retail level provides the dual map markers.
class BallControlTest final : public IMod {
public:
    explicit BallControlTest(IBML *bml) : IMod(bml) {}
    const char *GetID() override { return "BallControlTest"; }
    const char *GetVersion() override { return "1.0.0"; }
    const char *GetName() override { return "Ball Control Test"; }
    const char *GetAuthor() override { return "BML"; }
    const char *GetDescription() override { return "Checks real ball placement and transformation"; }
    DECLARE_BML_VERSION;

    void OnLoad() override {
        ProbeReport::Reset();
        auto *manager = static_cast<CKInputManager *>(
            m_BML->GetCKContext()->GetManagerByGuid(INPUT_MANAGER_GUID));
        if (!manager || !m_Input.Attach(manager))
            ProbeReport::Fail("input");
    }

    void OnUnload() override { m_Input.Detach(); }

    void OnLoadObject(const char *, CKBOOL map, const char *, CK_CLASSID,
                      CKBOOL, CKBOOL, CKBOOL, CKBOOL, XObjectArray *, CKObject *) override {
        if (!map)
            return;
        auto *ck = m_BML->GetCKContext();
        auto marker = [&](std::string name) {
            auto *object = static_cast<CK3dObject *>(ck->CreateObject(CKCID_3DOBJECT, name.data()));
            if (!object) {
                ProbeReport::Fail("marker");
                return;
            }
            ck->GetCurrentScene()->AddObjectToScene(object);
            VxVector position(19.f, 75.f, 21.f);
            object->SetPosition(&position);
            object->Show();
        };
        marker("PS_FourFlames_01_Dual");
        auto points = [&](const char *name, const char *prefix) {
            auto *group = m_BML->GetGroupByName(name);
            if (!group)
                return ProbeReport::Fail("group");
            for (int i = 1; i <= group->GetObjectCount(); ++i)
                marker(prefix + std::to_string(i) + "_Dual");
        };
        points("PC_Checkpoints", "PC_TwoFlames_0");
        points("PR_Resetpoints", "PR_Resetpoint_0");
    }

    void OnProcess() override {
        if (ProbeReport::Reported())
            return;
        if (m_BML->IsPlaying() && !m_Placed) {
            auto *reset = m_BML->Get3dObjectByName("PR_Resetpoint_01_Dual");
            auto *types = m_BML->GetArrayByName("Physicalize_GameBall");
            CKSTRING name = nullptr;
            if (reset && !reset->IsVisible() && types && types->GetElementValue(2, 0, &name) && name) {
                auto *ball = m_BML->Get3dObjectByName((std::string(name) + "_Dual").c_str());
                if (ball && ball->IsVisible()) {
                    VxVector a, b;
                    ball->GetPosition(&a);
                    reset->GetPosition(&b);
                    m_Placed = (a - b).Magnitude() < 2.f;
                }
            }
        }
        if (!ProbeReport::Started())
            return;
        auto *level = m_BML->GetArrayByName("CurrentLevel");
        auto *ball = level ? level->GetElementObject(0, 1) : nullptr;
        if (!ball || !ball->GetName())
            return ProbeReport::Fail("missing-ball");
        if (++m_Frame == 1) {
            if (!m_Placed)
                return ProbeReport::Fail("dual-placement");
            if (!m_BML->FindMod("BallancePlayer") || !m_BML->FindMod("DebugUtilities"))
                return ProbeReport::Fail("missing-mod");
            if (std::strcmp(ball->GetName(), "Ball_Wood"))
                return ProbeReport::Fail("initial-ball");
            m_BML->EnableCheat(true);
            m_Input.SetEnabled(true);
            m_Input.SetMask(GameplayKeyStone);
        } else if (m_Frame == 3) {
            m_Input.SetMask(GameplayKeyNone);
        } else if (m_Frame > 4 && !std::strcmp(ball->GetName(), "Ball_Stone")) {
            m_Input.SetEnabled(false);
            m_BML->EnableCheat(false);
            ProbeReport::Pass("dual-placement-and-stone");
        } else if (m_Frame > 600) {
            ProbeReport::Fail("stone-timeout");
        }
    }

private:
    GameplayInputDriver m_Input;
    bool m_Placed = false;
    int m_Frame = 0;
};
} // namespace

BML_PLAYER_PROBE_EXPORTS()
BML_MOD_ENTRY(IMod *) BMLEntry(IBML *bml) { return new BallControlTest(bml); }
BML_MOD_ENTRY(void) BMLExit(IMod *mod) { delete mod; }
