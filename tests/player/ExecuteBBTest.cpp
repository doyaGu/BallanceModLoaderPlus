#include <BML/ExecuteBB.h>
#include <BML/Guids/Hooks.h>
#include <BML/ScriptHelper.h>
#include <BML/Gui/Input.h>
#include <BML/Gui/Label.h>
#include <BML/IBML.h>
#include <BML/ILogger.h>
#include <BML/IMod.h>

#include "PlayerProbe.h"

#include <chrono>
#include <cmath>
#include <cstring>

namespace {

// Reads the 2D Text Block a Label keeps, which is otherwise only visible to
// the Gui that owns the element.
template <typename Element>
class GuiProbe final : public Element {
public:
    using Element::Element;
    [[nodiscard]] CKBehavior *Block() const { return this->m_Text2d; }
};

[[nodiscard]] bool SameText(const char *actual, const char *expected) {
    return actual && std::strcmp(actual, expected) == 0;
}

// Probes the ExecuteBB physics operations on a body the test owns. The Player
// flow around it belongs to PlayerFlowDriver, so this Mod only runs once the
// driver reports a settled level and only touches its own object.
class ExecuteBBTest final : public IMod {
public:
    explicit ExecuteBBTest(IBML *bml) : IMod(bml) {
        AddDependency("BML");
    }

    const char *GetID() override { return "ExecuteBBTest"; }
    const char *GetVersion() override { return "1.0.0"; }
    const char *GetName() override { return "ExecuteBB Test"; }
    const char *GetAuthor() override { return "BML"; }
    const char *GetDescription() override {
        return "Probes the ExecuteBB physics operations in Ballance Player";
    }
    DECLARE_BML_VERSION;

    void OnLoad() override { BML::PlayerTest::ProbeReport::Reset(); }

    void OnProcess() override {
        using BML::PlayerTest::ProbeReport;
        if (!ProbeReport::Started() || ProbeReport::Reported())
            return;
        if (m_Phase == Phase::Idle) {
            m_StartedAt = std::chrono::steady_clock::now();
            SetPhase(Phase::Create);
        }
        if (std::chrono::steady_clock::now() - m_StartedAt > kProbeTimeout) {
            Report(false, "probe-timeout");
            return;
        }

        switch (m_Phase) {
        case Phase::Create:
            CreateBody();
            break;
        case Phase::Body:
            Push();
            break;
        case Phase::Push:
            Pull();
            break;
        case Phase::Pull:
            Release();
            break;
        case Phase::Released:
            Check();
            break;
        default:
            break;
        }
    }

    void OnPhysicalize(CK3dEntity *target, CKBOOL, float, float, float, const char *,
                       CKBOOL, CKBOOL, CKBOOL, float, float, const char *, VxVector,
                       int, CKMesh **, int, VxVector *, float *, int, CKMesh **) override {
        if (target == m_Body)
            m_PhysicalizeSeen = true;
    }

    void OnUnphysicalize(CK3dEntity *target) override {
        if (target == m_Body)
            m_UnphysicalizeSeen = true;
    }

    void OnUnload() override { DestroyBody(); }

private:
    enum class Phase {
        Idle,
        Create,
        Body,
        Push,
        Pull,
        Released,
        Done,
    };

    static constexpr float kForceMagnitude = 1000.0f;
    static constexpr float kMinimumTravel = 0.01f;
    static constexpr float kReleasedX = 321.0f;
    static constexpr float kReleaseTolerance = 0.05f;
    static constexpr auto kProbeTimeout = std::chrono::seconds(30);
    static constexpr auto kPhysicalizationSettleTime = std::chrono::milliseconds(500);
    static constexpr auto kForceObservationTimeout = std::chrono::seconds(5);
    static constexpr auto kReleaseObservationTime = std::chrono::milliseconds(250);

    void CreateBody() {
        CKContext *context = m_BML->GetCKContext();
        CKLevel *level = context ? context->GetCurrentLevel() : nullptr;
        CKScene *scene = context ? context->GetCurrentScene() : nullptr;
        if (!context || !level || !scene)
            return;

        auto *body = CK3dObject::Cast(context->CreateObject(
            CKCID_3DOBJECT, const_cast<char *>("__BML_ExecuteBB_Test"),
            static_cast<CK_OBJECTCREATION_OPTIONS>(CK_OBJECTCREATION_DYNAMIC |
                                                    CK_OBJECTCREATION_ACTIVATE)));
        if (!body) {
            Report(false, "body-create-failed");
            return;
        }

        m_Body = body;
        if (level->AddObject(m_Body) != CK_OK) {
            Report(false, "body-add-failed");
            return;
        }
        if (scene != level->GetLevelScene())
            scene->AddObject(m_Body);
        scene->Activate(m_Body, TRUE);

        const VxVector origin(0.0f, 0.0f, 5000.0f);
        m_Body->SetPosition(&origin);
        m_InitialX = ReadX();

        ExecuteBB::PhysicalizeBall(
            m_Body, FALSE, 0.0f, 0.0f, 1.0f, "", FALSE, FALSE, FALSE,
            0.0f, 0.0f, "", VxVector(), VxVector(), 2.0f);
        m_Physicalized = true;
        SetPhase(Phase::Body);
    }

    void Push() {
        if (!PhaseDone(kPhysicalizationSettleTime))
            return;

        if (!BodyPositionIsFinite()) {
            Report(false, "invalid-body-position");
            return;
        }

        m_PushStartX = ReadX();
        ExecuteBB::SetPhysicsForce(m_Body, VxVector(), nullptr,
                                   VxVector(1.0f, 0.0f, 0.0f), nullptr,
                                   kForceMagnitude);
        m_ForceSet = true;
        SetPhase(Phase::Push);
    }

    void Pull() {
        if (!BodyPositionIsFinite()) {
            Report(false, "invalid-positive-force-position");
            return;
        }

        m_PushedX = ReadX();
        if (m_PushedX - m_PushStartX <= kMinimumTravel) {
            if (PhaseDone(kForceObservationTimeout))
                Report(false, "positive-force-no-motion");
            return;
        }
        ExecuteBB::SetPhysicsForce(m_Body, VxVector(), nullptr,
                                   VxVector(-1.0f, 0.0f, 0.0f), nullptr,
                                   kForceMagnitude);
        SetPhase(Phase::Pull);
    }

    void Release() {
        if (!BodyPositionIsFinite()) {
            Report(false, "invalid-reverse-force-position");
            return;
        }

        m_PulledX = ReadX();
        if (m_PushedX - m_PulledX <= kMinimumTravel) {
            if (PhaseDone(kForceObservationTimeout))
                Report(false, "reverse-force-no-motion");
            return;
        }
        ExecuteBB::UnsetPhysicsForce(m_Body);
        m_ForceSet = false;
        ExecuteBB::Unphysicalize(m_Body);
        m_Physicalized = false;

        const VxVector released(kReleasedX, 0.0f, 5000.0f);
        m_Body->SetPosition(&released);
        SetPhase(Phase::Released);
    }

    void Check() {
        if (!PhaseDone(kReleaseObservationTime))
            return;

        m_ReleasedX = ReadX();
        const float pushTravel = m_PushedX - m_PushStartX;
        const float pullTravel = m_PushedX - m_PulledX;
        const bool physics = BodyPositionIsFinite() &&
                             pushTravel > kMinimumTravel &&
                             pullTravel > kMinimumTravel &&
                             std::fabs(m_ReleasedX - kReleasedX) <= kReleaseTolerance &&
                             m_PhysicalizeSeen && m_UnphysicalizeSeen;
        m_GuiPassed = CheckGui();
        if (!physics || !m_GuiPassed) {
            Report(false, physics ? "gui-mismatch" : "result-mismatch");
            return;
        }
        const bool graph = CheckCreatedBlocks();
        Report(graph, graph ? "completed" : "created-blocks-mismatch");
    }

    bool CheckCreatedBlocks() {
        auto *ck = m_Body->GetCKContext();
        auto *root = CKBehavior::Cast(ck->CreateObject(
            CKCID_BEHAVIOR, "__BML_ExecuteBB_Graph", CK_OBJECTCREATION_DYNAMIC));
        if (!root)
            return false;
        root->UseGraph();
        root->SetType(CKBEHAVIORTYPE_SCRIPT);
        if (m_Body->AddScript(root) != CK_OK) {
            ck->DestroyObject(root);
            return false;
        }
        // The raw factories allow an initially empty target. The caller wires
        // these nodes after creation, independently of the managed Call API.
        auto *ball = ExecuteBB::CreatePhysicalizeBall(root);
        auto *convex = ExecuteBB::CreatePhysicalizeConvex(root);
        auto *concave = ExecuteBB::CreatePhysicalizeConcave(root);
        auto *force = ExecuteBB::CreateSetPhysicsForce(root);
        auto *impulse = ExecuteBB::CreatePhysicsImpulse(root);
        auto *wake = ExecuteBB::CreatePhysicsWakeUp(root);
        auto *load = ExecuteBB::CreateObjectLoad(root);
        auto *send = ExecuteBB::CreateSendMessage(root, "__BML_ExecuteBB", m_Body);
        if (!ball || ball->GetInputParameterCount() != 13 ||
            !convex || convex->GetInputParameterCount() != 12 ||
            !concave || concave->GetInputParameterCount() != 12 ||
            !force || !impulse || !wake || !load || !send ||
            send->GetInputParameterObject(1) != m_Body)
            return false;

        auto legacyLayout = [](CKBehavior *bb) {
            return bb && bb->GetPrototypeGuid() == HOOKS_HOOKBLOCK_GUID &&
                   bb->GetLocalParameterCount() == 3 &&
                   bb->GetLocalParameter(0)->GetGUID() == CKPGUID_POINTER &&
                   bb->GetLocalParameter(1)->GetGUID() == CKPGUID_POINTER &&
                   bb->GetLocalParameter(2)->GetGUID() == CKPGUID_BOOL;
        };
        auto *raw = ScriptHelper::CreateBB(root, HOOKS_HOOKBLOCK_GUID);
        if (!legacyLayout(raw) || !raw->CreateInput("In") ||
            !raw->CreateOutput("A") || !raw->CreateOutput("B"))
            return false;
        raw->ActivateInput(0);
        raw->Execute(0);
        if (!raw->IsOutputActive(0) || !raw->IsOutputActive(1))
            return false;

        auto *hook = ExecuteBB::CreateHookBlock(root, [](const CKBehaviorContext *frame, void *arg) {
            auto *self = static_cast<ExecuteBBTest *>(arg);
            self->m_HookSeen = frame->Behavior;
            return int(CKBR_GENERICERROR);
        }, this, 2, 2);
        void *argument = nullptr;
        if (!legacyLayout(hook) || hook->GetParent() != root || hook->GetInputCount() != 2 ||
            hook->GetOutputCount() != 2 || hook->GetLocalParameterValue(1, &argument) != CK_OK ||
            argument != this)
            return false;
        hook->ActivateInput(1);
        hook->Execute(0);
        if (m_HookSeen != hook || !hook->IsOutputActive(0) || !hook->IsOutputActive(1))
            return false;
        CKBOOL automatic = FALSE;
        hook->SetLocalParameterValue(2, &automatic, sizeof automatic);
        hook->ActivateOutput(0, FALSE);
        hook->ActivateOutput(1, FALSE);
        hook->ActivateInput(0);
        hook->Execute(0);
        if (hook->IsOutputActive(0) || hook->IsOutputActive(1))
            return false;
        auto *context = m_BML->GetCKContext();
        auto *copy = CKBehavior::Cast(context->CopyObject(hook));
        if (!legacyLayout(copy))
            return false;
        copy->ActivateInput(0);
        copy->Execute(0);
        const bool passed = m_HookSeen == hook && copy->IsOutputActive(0) && copy->IsOutputActive(1);
        context->DestroyObject(copy);
        if (!passed)
            return false;
        auto count = root->GetSubBehaviorCount();
        return !ExecuteBB::CreateHookBlock(root, nullptr, nullptr, -1, 0) &&
               root->GetSubBehaviorCount() == count;
    }

    // A BGui Label owns a 2D Text Block in Level_Init, and an Input draws its
    // caret as a backspace in that Block's text.
    [[nodiscard]] bool CheckGui() const {
        CKBehavior *script = m_BML ? m_BML->GetScriptByName("Level_Init") : nullptr;
        if (!script)
            return false;

        GuiProbe<BGui::Label> label("__BML_ExecuteBB_Label");
        label.SetText("label-probe");
        const bool labelPassed = label.Block() &&
                                 label.Block()->GetParent() == script &&
                                 SameText(label.GetText(), "label-probe");
        label.Process();

        GuiProbe<BGui::Input> input("__BML_ExecuteBB_Input");
        input.SetText("input-probe");
        const bool inputPassed = input.Block() &&
                                 input.Block()->GetParent() == script &&
                                 SameText(input.GetText(), "input-probe") &&
                                 SameText(input.Label::GetText(), "input-probe\b");
        input.Process();
        return labelPassed && inputPassed;
    }

    void Report(bool passed, const char *reason) {
        SetPhase(Phase::Done);
        if (m_Body) {
            if (m_ForceSet) {
                ExecuteBB::UnsetPhysicsForce(m_Body);
                m_ForceSet = false;
            }
            if (m_Physicalized) {
                ExecuteBB::Unphysicalize(m_Body);
                m_Physicalized = false;
            }
        }
        GetLogger()->Info(
            "ExecuteBB probe: status=%s reason=%s x0=%.6f push_start=%.6f "
            "pushed=%.6f pulled=%.6f released=%.6f physicalize_event=%s "
            "unphysicalize_event=%s gui=%s",
            passed ? "pass" : "fail", reason, m_InitialX, m_PushStartX,
            m_PushedX, m_PulledX, m_ReleasedX,
            m_PhysicalizeSeen ? "true" : "false",
            m_UnphysicalizeSeen ? "true" : "false",
            m_GuiPassed ? "true" : "false");
        DestroyBody();
        if (passed)
            BML::PlayerTest::ProbeReport::Pass(reason);
        else
            BML::PlayerTest::ProbeReport::Fail(reason);
    }

    void DestroyBody() {
        if (!m_Body)
            return;
        CKContext *context = m_BML ? m_BML->GetCKContext() : nullptr;
        if (context)
            context->DestroyObject(m_Body);
        m_Body = nullptr;
    }

    void SetPhase(Phase phase) {
        m_Phase = phase;
        m_PhaseStartedAt = std::chrono::steady_clock::now();
    }

    [[nodiscard]] bool PhaseDone(
        std::chrono::steady_clock::duration duration) const {
        return std::chrono::steady_clock::now() - m_PhaseStartedAt >= duration;
    }

    float ReadX() const {
        VxVector position;
        m_Body->GetPosition(&position);
        return position.x;
    }

    [[nodiscard]] bool BodyPositionIsFinite() const {
        if (!m_Body)
            return false;
        VxVector position;
        m_Body->GetPosition(&position);
        return std::isfinite(position.x) && std::isfinite(position.y) &&
               std::isfinite(position.z);
    }

    Phase m_Phase = Phase::Idle;
    CK3dObject *m_Body = nullptr;
    CKBehavior *m_HookSeen = nullptr;
    float m_InitialX = 0.0f;
    float m_PushStartX = 0.0f;
    float m_PushedX = 0.0f;
    float m_PulledX = 0.0f;
    float m_ReleasedX = 0.0f;
    bool m_PhysicalizeSeen = false;
    bool m_UnphysicalizeSeen = false;
    bool m_Physicalized = false;
    bool m_ForceSet = false;
    bool m_GuiPassed = false;
    std::chrono::steady_clock::time_point m_StartedAt{};
    std::chrono::steady_clock::time_point m_PhaseStartedAt{};
};

} // namespace

BML_PLAYER_PROBE_EXPORTS()

BML_MOD_ENTRY(IMod *) BMLEntry(IBML *bml) {
    return new ExecuteBBTest(bml);
}

BML_MOD_ENTRY(void) BMLExit(IMod *mod) {
    delete mod;
}
