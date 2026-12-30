#include <BML/Behavior.hpp>
#include <BML/ExecuteBB.h>
#include <BML/IMod.h>
#include <BML/IBML.h>
#include <BML/ILogger.h>
#include "PlayerProbe.h"

#include <chrono>

namespace {
using BML::PlayerTest::ProbeReport;
class BehaviorPatchTest final : public IMod {
public:
    explicit BehaviorPatchTest(IBML *bml) : IMod(bml) {
        AddDependency("BML");
    }

    const char *GetID() override { return "BehaviorPatchTest"; }
    const char *GetVersion() override { return "1.0.0"; }
    const char *GetName() override { return "Behavior Patch Test"; }
    const char *GetAuthor() override { return "BML"; }
    const char *GetDescription() override {
        return "Validates the Loader-owned Behavior Patch implementation";
    }
    DECLARE_BML_VERSION;

    void OnLoad() override { ProbeReport::Reset(); }

    void OnProcess() override {
        if (!ProbeReport::Started() || ProbeReport::Reported())
            return;
        ++m_Frame;
        switch (m_State) {
        case State::CreateVisual: CreateVisualGraph(); break;
        case State::ShowBaseline: ShowBaseline(); break;
        case State::ApplyVisual: ApplyVisualPatch(); break;
        case State::ShowPatched: ShowPatched(); break;
        case State::CloseVisual: CloseVisualPatch(); break;
        case State::ShowRestored:
            if (ObserveVisualExecution("restored", 1, 2)) {
                DestroyGraph();
                Finish(true, "complete");
            }
            break;
        }
    }

    void OnUnload() override {
        if (m_Patch.IsValid())
            (void)m_Patch.Close();
        DestroyGraph();
    }

private:
    enum class State { CreateVisual, ShowBaseline, ApplyVisual, ShowPatched, CloseVisual, ShowRestored };

    void Finish(bool passed, const char *reason) {
        if (passed)
            ProbeReport::Pass(reason);
        else
            ProbeReport::Fail(reason);
    }

    CKBehaviorLink *AddLink(CKBehaviorIO *source, CKBehaviorIO *sink) {
        CKContext *context = m_BML ? m_BML->GetCKContext() : nullptr;
        auto *link = context ? static_cast<CKBehaviorLink *>(
            context->CreateObject(CKCID_BEHAVIORLINK, nullptr,
                                  CK_OBJECTCREATION_DYNAMIC)) : nullptr;
        if (!link || link->SetInBehaviorIO(source) != CK_OK ||
            link->SetOutBehaviorIO(sink) != CK_OK ||
            m_Graph->AddSubBehaviorLink(link) != CK_OK) {
            if (context && link)
                context->DestroyObject(link);
            return nullptr;
        }
        link->SetInitialActivationDelay(0);
        link->SetActivationDelay(0);
        return link;
    }

    void RunGraph() {
        CKScene *scene = m_BML && m_BML->GetCKContext()
            ? m_BML->GetCKContext()->GetCurrentScene() : nullptr;
        if (!scene || !m_Graph)
            return;
        m_Graph->ActivateInput(0, FALSE);
        m_Graph->ActivateOutput(0, FALSE);
        if (m_Baseline) {
            m_Baseline->ActivateInput(0, FALSE);
            m_Baseline->ActivateOutput(0, FALSE);
        }
        scene->Activate(m_Graph, TRUE);
        m_Graph->ActivateInput(0, TRUE);
        m_ExecuteStarted = m_Frame;
        m_StageObserved = false;
        m_StageLogged = false;
    }

    void CreateVisualGraph() {
        CKContext *context = m_BML ? m_BML->GetCKContext() : nullptr;
        CKLevel *level = context ? context->GetCurrentLevel() : nullptr;
        CKScene *scene = context ? context->GetCurrentScene() : nullptr;
        if (!context || !level || !scene)
            return;

        m_Display = static_cast<CK2dEntity *>(context->CreateObject(
            CKCID_2DENTITY,
            const_cast<CKSTRING>("__BML_Visible_Patch_Result"),
            CK_OBJECTCREATION_DYNAMIC));
        if (!m_Display || level->AddObject(m_Display) != CK_OK) {
            Finish(false, "visual-display-create");
            DestroyGraph();
            return;
        }
        m_Display->SetHomogeneousCoordinates();
        m_Display->EnableClipToCamera(false);
        m_Display->EnableRatioOffset(false);
        m_Display->SetPosition(Vx2DVector(0.04f, 0.05f), TRUE);
        m_Display->SetSize(Vx2DVector(0.88f, 0.42f), TRUE);
        m_Display->SetZOrder(100);
        m_Display->Show(CKSHOW);
        if (scene != level->GetLevelScene())
            scene->AddObject(m_Display);
        scene->Activate(m_Display, TRUE);

        m_PatchDisplay = static_cast<CK2dEntity *>(context->CreateObject(
            CKCID_2DENTITY,
            const_cast<CKSTRING>("__BML_Visible_Patch_Node_Result"),
            CK_OBJECTCREATION_DYNAMIC));
        if (!m_PatchDisplay || level->AddObject(m_PatchDisplay) != CK_OK) {
            Finish(false, "visual-patch-display-create");
            DestroyGraph();
            return;
        }
        m_PatchDisplay->SetHomogeneousCoordinates();
        m_PatchDisplay->EnableClipToCamera(false);
        m_PatchDisplay->EnableRatioOffset(false);
        m_PatchDisplay->SetPosition(Vx2DVector(0.04f, 0.05f), TRUE);
        m_PatchDisplay->SetSize(Vx2DVector(0.88f, 0.42f), TRUE);
        m_PatchDisplay->SetZOrder(101);
        m_PatchDisplay->Show(CKSHOW);
        if (scene != level->GetLevelScene())
            scene->AddObject(m_PatchDisplay);
        scene->Activate(m_PatchDisplay, TRUE);

        m_Graph = CKBehavior::Cast(context->CreateObject(
            CKCID_BEHAVIOR,
            const_cast<CKSTRING>("__BML_Visible_Patch_Graph"),
            CK_OBJECTCREATION_DYNAMIC));
        if (!m_Graph) {
            Finish(false, "visual-graph-create");
            DestroyGraph();
            return;
        }
        m_Graph->UseGraph();
        m_Graph->SetType(CKBEHAVIORTYPE_SCRIPT);
        if (m_Graph->SetOwner(m_Display, FALSE) != CK_OK ||
            !m_Graph->CreateInput("Start") ||
            !m_Graph->CreateOutput("Done") ||
            m_Display->AddScript(m_Graph) != CK_OK) {
            Finish(false, "visual-graph-layout");
            DestroyGraph();
            return;
        }

        m_Baseline = ExecuteBB::Create2DText(
            m_Graph, m_Display, ExecuteBB::GAMEFONT_01,
            "BEHAVIOR PATCH\nORIGINAL GRAPH\n1 NODE  2 LINKS",
            ALIGN_TOPLEFT, VxRect(8.0f, 8.0f, 8.0f, 8.0f),
            Vx2DVector(0.0f, 0.0f), Vx2DVector(0.0f, 0.0f),
            nullptr, 0.1f, nullptr, TEXT_SCREEN | TEXT_WORDWRAP);
        if (!m_Baseline || !m_Baseline->GetInput(0) ||
            !m_Baseline->GetOutput(0)) {
            Finish(false, "visual-baseline-create");
            DestroyGraph();
            return;
        }
        m_Entry = AddLink(m_Graph->GetInput(0), m_Baseline->GetInput(0));
        m_Anchor = AddLink(m_Baseline->GetOutput(0), m_Graph->GetOutput(0));
        if (!m_Entry || !m_Anchor ||
            m_Graph->GetSubBehaviorCount() != 1 ||
            m_Graph->GetSubBehaviorLinkCount() != 2) {
            Finish(false, "visual-graph-layout");
            DestroyGraph();
            return;
        }
        m_AnchorId = m_Anchor->GetID();
        RunGraph();
        m_State = State::ShowBaseline;
    }

    bool ObserveVisualExecution(const char *stage, int nodes, int links) {
        if (!m_StageObserved && m_Graph && m_Graph->GetOutput(0) &&
            m_Graph->GetOutput(0)->IsActive()) {
            m_StageObserved = true;
        }
        if (!m_StageObserved) {
            if (m_Frame - m_ExecuteStarted > 20)
                Finish(false, stage);
            return false;
        }
        if (!m_StageLogged) {
            m_StageLogged = true;
            m_VisualStageAt = std::chrono::steady_clock::now();
            GetLogger()->Info(
                "Behavior patch visual: stage=%s anchor=%d nodes=%d links=%d",
                stage, static_cast<int>(m_AnchorId), nodes, links);
        }
        return std::chrono::steady_clock::now() - m_VisualStageAt >=
            std::chrono::milliseconds(1500);
    }

    void ShowBaseline() {
        if (ObserveVisualExecution("baseline", 1, 2))
            m_State = State::ApplyVisual;
    }

    void ApplyVisualPatch() {
        CKScene *scene = m_BML && m_BML->GetCKContext()
            ? m_BML->GetCKContext()->GetCurrentScene() : nullptr;
        if (scene && m_Graph)
            scene->DeActivate(m_Graph);
        BML::Context ctx(this);
        auto api = ctx.Behavior();
        auto original = api.Inspect(ctx.Reference(m_Graph->GetID()).ValueOr({}));
        if (!original || original->Nodes().size() != 1) {
            Finish(false, "inspect-baseline");
            return;
        }
        auto anchor = original->NextLink(original->Nodes().front().Out(0));
        if (!anchor) {
            Finish(false, "inspect-anchor");
            return;
        }
        auto edit = original->Edit();
        BML::Text2DOptions options;
        options.Text = "PATCH BB EXECUTED\n2 NODES  3 LINKS";
        options.FontIndex = ExecuteBB::GAMEFONT_01;
        options.Flags = TEXT_SCREEN | TEXT_WORDWRAP;
        options.Alignment = ALIGN_TOPLEFT;
        auto text = edit.CreateText2D(ctx.Reference(m_PatchDisplay->GetID()).ValueOr({}), options);
        edit.Insert(*anchor, text);
        auto applied = api.Commit(edit, "player-visible-text-splice");
        if (!applied || !applied->IsValid() || m_Anchor->GetID() != m_AnchorId ||
            m_Anchor->GetOutBehaviorIO() == m_Graph->GetOutput(0) ||
            m_Graph->GetSubBehaviorCount() != 2 || m_Graph->GetSubBehaviorLinkCount() != 3) {
            GetLogger()->Error("Behavior patch: splice rejected (%d)", applied.Code());
            Finish(false, "visual-patch-apply");
            return;
        }
        m_Patch = applied.Take();
        RunGraph();
        m_State = State::ShowPatched;
    }

    void ShowPatched() {
        if (ObserveVisualExecution("active", 2, 3)) {
            m_State = State::CloseVisual;
        }
    }

    bool RestoredVisualGraph() const {
        return m_Graph && m_Anchor && m_Anchor->GetID() == m_AnchorId &&
            m_Anchor->GetOutBehaviorIO() == m_Graph->GetOutput(0) &&
            m_Graph->GetSubBehaviorCount() == 1 &&
            m_Graph->GetSubBehaviorLinkCount() == 2;
    }

    void CloseVisualPatch() {
        CKScene *scene = m_BML && m_BML->GetCKContext()
            ? m_BML->GetCKContext()->GetCurrentScene() : nullptr;
        if (scene && m_Graph)
            scene->DeActivate(m_Graph);
        if (!m_Patch.Close() || m_Patch.IsValid() || !RestoredVisualGraph()) {
            Finish(false, "visual-patch-close");
            return;
        }
        RunGraph();
        m_State = State::ShowRestored;
    }

    void DestroyGraph() {
        CKContext *context = m_BML ? m_BML->GetCKContext() : nullptr;
        if (!context)
            return;
        if (m_Graph && m_Entry) {
            m_Graph->RemoveSubBehaviorLink(m_Entry);
            context->DestroyObject(m_Entry);
        }
        m_Entry = nullptr;
        if (m_Graph && m_Anchor) {
            m_Graph->RemoveSubBehaviorLink(m_Anchor);
            context->DestroyObject(m_Anchor);
        }
        m_Anchor = nullptr;
        m_AnchorId = 0;
        if (m_Graph && m_Baseline)
            m_Graph->RemoveSubBehavior(m_Baseline);
        if (m_Baseline)
            context->DestroyObject(m_Baseline);
        m_Baseline = nullptr;
        if (m_Display && m_Graph)
            (void) m_Display->RemoveScript(m_Graph->GetID());
        if (m_Graph)
            context->DestroyObject(m_Graph);
        m_Graph = nullptr;
        if (m_Display)
            context->DestroyObject(m_Display);
        m_Display = nullptr;
        if (m_PatchDisplay)
            context->DestroyObject(m_PatchDisplay);
        m_PatchDisplay = nullptr;
    }

    BML::Patch m_Patch;
    CKBehavior *m_Graph = nullptr;
    CKBehavior *m_Baseline = nullptr;
    CK2dEntity *m_Display = nullptr;
    CK2dEntity *m_PatchDisplay = nullptr;
    CKBehaviorLink *m_Entry = nullptr;
    CKBehaviorLink *m_Anchor = nullptr;
    CK_ID m_AnchorId = 0;
    State m_State = State::CreateVisual;
    int m_Frame = 0;
    int m_ExecuteStarted = 0;
    std::chrono::steady_clock::time_point m_VisualStageAt{};
    bool m_StageObserved = false;
    bool m_StageLogged = false;
};
} // namespace

BML_PLAYER_PROBE_EXPORTS()

BML_MOD_ENTRY(IMod *) BMLEntry(IBML *bml) {
    return new BehaviorPatchTest(bml);
}

BML_MOD_ENTRY(void) BMLExit(IMod *mod) {
    delete mod;
}
