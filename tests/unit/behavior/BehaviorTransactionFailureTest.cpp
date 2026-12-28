#include "Behavior/Engine/Access.h"
#include "Behavior/Engine/Message.h"
#include "Behavior/Engine/Scope.h"
#include "Behavior/Install/Installations.h"

#include <memory_resource>
#include <gtest/gtest.h>

namespace {
using namespace BML::Behavior::Internal;

CKBehavior *rejectGraph = nullptr;
CKBehavior *foreignParent = nullptr;

class FailingRegistry final : public std::pmr::memory_resource {
public:
    bool FailNext = false;
    unsigned Failures = 0;
private:
    void *do_allocate(std::size_t bytes, std::size_t alignment) override {
        if (std::exchange(FailNext, false)) {
            ++Failures;
            throw std::bad_alloc();
        }
        return std::pmr::new_delete_resource()->allocate(bytes, alignment);
    }
    void do_deallocate(void *memory, std::size_t bytes, std::size_t alignment) override {
        std::pmr::new_delete_resource()->deallocate(memory, bytes, alignment);
    }
    bool do_is_equal(const std::pmr::memory_resource &other) const noexcept override {
        return this == &other;
    }
};

class BehaviorTransactionFailure : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(CKStartUp(), CK_OK);
        ASSERT_EQ(CKCreateContext(&context, nullptr, 0,
                                  CK_CONFIG_DISABLEDINPUT | CK_CONFIG_DISABLEDSOUND), CK_OK);
        graph = MakeGraph("target");
        ASSERT_NE(graph, nullptr);
    }
    void TearDown() override {
        rejectGraph = foreignParent = nullptr;
        if (context)
            CKCloseContext(context);
        CKShutdown();
    }
    CKBehavior *MakeGraph(const char *name) {
        auto *node = CKBehavior::Cast(context->CreateObject(CKCID_BEHAVIOR, const_cast<char *>(name)));
        if (node)
            node->UseGraph();
        return node;
    }
    static ObjectRef Issue(const void *object) {
        if (!object)
            return {};
        auto *native = static_cast<const CKObject *>(object);
        return {1, static_cast<std::uint32_t>(const_cast<CKObject *>(native)->GetID()), 1};
    }

    CKContext *context = nullptr;
    CKBehavior *graph = nullptr;
};

} // namespace

namespace BML::Behavior::Internal::Engine {
// Reparent the graph after a real node was created so the inverse detects a conflict.
int Send(CKContext *context, CKBehavior *behavior, CKDWORD message,
         const CKBehaviorContext *frame) {
    if (message == CKM_BEHAVIOREDITED && behavior == rejectGraph && rejectGraph) {
        rejectGraph = nullptr;
        Engine::SetParentId(behavior, foreignParent);
        return CKERR_INVALIDPARAMETER;
    }
    Scope scope(context, behavior, frame);
    return behavior->CallCallbackFunction(message);
}
} // namespace BML::Behavior::Internal::Engine

namespace {
TEST_F(BehaviorTransactionFailure, DeferredSubmissionSeparatesApplyAndInverseErrors) {
    Runtime runtime(context, Issue);
    auto source = MakeCKGraphSource(context, runtime, Issue);
    Installations edits(context, runtime, nullptr, *source,
        [&](const ObjectRef &ref) { return context->GetObject(ref.Slot); }, Issue);
    SessionOwner owner{"mod", 1};
    auto program = std::make_shared<Program>();
    program->AddGraph("child");
    Installations::Target target;
    target.Graph = Issue(graph);
    target.Body = program;
    target.Binding = 1;
    std::uintptr_t submission = 0;
    auto *manager = context->GetBehaviorManager();
    auto *previous = manager->m_CurrentBehavior;
    manager->m_CurrentBehavior = graph;
    auto submitted = edits.SubmitEdit(owner, "fault", false, {target}, {}, submission);
    manager->m_CurrentBehavior = previous;
    ASSERT_TRUE(submitted) << submitted.Message;
    ASSERT_NE(submission, 0u);
    ASSERT_EQ(graph->GetSubBehaviorCount(), 0);
    foreignParent = MakeGraph("changed parent");
    ASSERT_NE(foreignParent, nullptr);
    rejectGraph = graph;
    edits.ProcessFrame();
    Installations::SubmissionInfo info;
    ASSERT_TRUE(edits.ReadSubmission(owner, submission, info));
    EXPECT_EQ(info.State, Installations::SubmissionState::Conflicted);
    EXPECT_EQ(info.ApplyFailure.Code, Error::CallbackFailed);
    EXPECT_EQ(info.ApplyFailure.CkError, CKERR_INVALIDPARAMETER);
    EXPECT_EQ(info.ApplyFailure.Details.Stage, Phase::Edit);
    EXPECT_EQ(info.RestoreFailure.Code, Error::RevertConflict);
    EXPECT_EQ(info.RestoreFailure.CkError, CKERR_INVALIDOBJECT);
    EXPECT_EQ(info.RestoreFailure.Details.Stage, Phase::Teardown);
    EXPECT_EQ(graph->GetSubBehaviorCount(), 1);
    Engine::SetParentId(graph, nullptr);
    auto closed = edits.CloseSubmission(owner, submission);
    EXPECT_TRUE(closed) << closed.Message;
    EXPECT_EQ(graph->GetSubBehaviorCount(), 0);
}

TEST_F(BehaviorTransactionFailure, QueuedNativePatchKeepsItsApplyDiagnostic) {
    Runtime runtime(context, Issue);
    auto source = MakeCKGraphSource(context, runtime, Issue);
    Installations edits(context, runtime, nullptr, *source,
        [&](const ObjectRef &ref) { return context->GetObject(ref.Slot); }, Issue);
    SessionOwner owner{"mod", 1};
    Ops ops;
    ASSERT_TRUE(edits.Begin(owner, graph, "queued fault", ops));
    Node child;
    ASSERT_TRUE(edits.AddGraph(ops, "child", 0, child));
    auto *manager = context->GetBehaviorManager();
    auto *previous = manager->m_CurrentBehavior;
    manager->m_CurrentBehavior = graph;
    PatchId patch = 0;
    auto queued = edits.Apply(owner, ops, patch);
    manager->m_CurrentBehavior = previous;
    ASSERT_TRUE(queued);
    foreignParent = MakeGraph("changed parent");
    rejectGraph = graph;
    edits.ProcessFrame();
    PatchInfo info;
    ASSERT_TRUE(edits.Read(owner, patch, info));
    EXPECT_EQ(info.ApplyFailure.Code, Error::CallbackFailed);
    EXPECT_EQ(info.RestoreFailure.Code, Error::RevertConflict);
    Engine::SetParentId(graph, nullptr);
    EXPECT_TRUE(edits.Close(owner, patch));
    EXPECT_EQ(graph->GetSubBehaviorCount(), 0);
}

TEST_F(BehaviorTransactionFailure, ScriptSelectionRetainsBothFaultsAndCanCloseAfterRepair) {
    Runtime runtime(context, Issue);
    auto source = MakeCKGraphSource(context, runtime, Issue);
    Installations edits(context, runtime, nullptr, *source,
        [&](const ObjectRef &ref) { return context->GetObject(ref.Slot); }, Issue);
    SessionOwner owner{"mod", 1};
    auto program = std::make_shared<Program>();
    program->AddGraph("child");
    Installations::Rule rule;
    rule.Scripts.Name = "script";
    rule.Body = program;
    rule.Binding = 1;
    std::uintptr_t submission = 0;
    ASSERT_TRUE(edits.LoadScript("script", Issue(graph)));
    ASSERT_TRUE(edits.SubmitEdit(owner, "each fault", false, {}, {rule}, submission));
    foreignParent = MakeGraph("changed parent");
    rejectGraph = graph;
    EXPECT_FALSE(edits.ProcessFrame());
    Installations::SubmissionInfo info;
    ASSERT_TRUE(edits.ReadSubmission(owner, submission, info));
    EXPECT_EQ(info.ApplyFailure.Code, Error::CallbackFailed);
    EXPECT_EQ(info.RestoreFailure.Code, Error::RevertConflict);
    EXPECT_EQ(graph->GetSubBehaviorCount(), 1);
    Engine::SetParentId(graph, nullptr);
    EXPECT_TRUE(edits.CloseSubmission(owner, submission));
    EXPECT_EQ(graph->GetSubBehaviorCount(), 0);
}

TEST_F(BehaviorTransactionFailure, RegistryAllocationFailureLeavesGraphAndPatchKeyReusable) {
    FailingRegistry registry;
    struct DefaultResource {
        std::pmr::memory_resource *Previous;
        ~DefaultResource() { std::pmr::set_default_resource(Previous); }
    } restore{std::pmr::set_default_resource(&registry)};
    Runtime runtime(context, Issue);
    auto source = MakeCKGraphSource(context, runtime, Issue);
    CKEdit editor(context, runtime, nullptr, *source);
    Ops edit;
    ASSERT_TRUE(editor.Begin(graph, {"mod", "same key"}, edit));
    Node child;
    ASSERT_TRUE(editor.AddGraph(edit, "child", 0, child));
    Patch patch;
    // MSVC debug iterators can allocate a container proxy during construction.
    // Inject only at publication, after the editor and operation list exist.
    registry.FailNext = true;
    const Status failed = editor.Apply(edit, patch);
    EXPECT_EQ(registry.Failures, 1u);
    EXPECT_EQ(failed.CkError, CKERR_OUTOFMEMORY);
    EXPECT_FALSE(patch);
    EXPECT_EQ(graph->GetSubBehaviorCount(), 0);
    const Status retried = editor.Apply(edit, patch);
    ASSERT_TRUE(retried) << retried.Message;
    EXPECT_EQ(graph->GetSubBehaviorCount(), 1);
    EXPECT_TRUE(editor.Close(patch));
    EXPECT_EQ(graph->GetSubBehaviorCount(), 0);
}

TEST_F(BehaviorTransactionFailure, SubmissionSwitchesTwoScriptRulesOnTheSameHandle) {
    Runtime runtime(context, Issue);
    auto source = MakeCKGraphSource(context, runtime, Issue);
    Installations edits(context, runtime, nullptr, *source,
        [&](const ObjectRef &ref) { return context->GetObject(ref.Slot); }, Issue);
    const SessionOwner owner{"mod", 1};
    auto *energy = MakeGraph("energy");
    ASSERT_NE(energy, nullptr);
    ASSERT_TRUE(edits.LoadScript("Gameplay_Ingame", Issue(graph)));
    ASSERT_TRUE(edits.LoadScript("Gameplay_Energy", Issue(energy)));
    auto body = std::make_shared<Program>();
    body->AddGraph("installed");
    const Installations::Rule ingame{{"Gameplay_Ingame"}, 1, body};
    const Installations::Rule energyRule{{"Gameplay_Energy"}, 2, body};
    std::uintptr_t submission = 0;
    ASSERT_TRUE(edits.SubmitEdit(owner, "overclock lifecycle", false, {},
                                 {ingame, energyRule}, submission, false));
    ASSERT_NE(submission, 0u);
    ASSERT_TRUE(edits.ProcessFrame());
    Installations::SubmissionInfo info;
    ASSERT_TRUE(edits.ReadSubmission(owner, submission, info));
    EXPECT_FALSE(info.RequestedEnabled);
    EXPECT_EQ(info.State, Installations::SubmissionState::Disabled);
    EXPECT_EQ(graph->GetSubBehaviorCount(), 0);
    EXPECT_EQ(energy->GetSubBehaviorCount(), 0);

    ASSERT_TRUE(edits.SetSubmissionEnabled(owner, submission, true));
    ASSERT_TRUE(edits.ProcessFrame());
    ASSERT_TRUE(edits.ReadSubmission(owner, submission, info));
    EXPECT_TRUE(info.RequestedEnabled);
    EXPECT_EQ(info.State, Installations::SubmissionState::Applied);
    Installations::InstalledEdit before;
    ASSERT_TRUE(edits.FindInstallation(owner, submission, Issue(graph), 1, before));
    ASSERT_EQ(energy->GetSubBehaviorCount(), 1);

    auto *manager = context->GetBehaviorManager();
    auto *previous = std::exchange(manager->m_CurrentBehavior, graph);
    const auto queuedDisable = edits.SetSubmissionEnabled(owner, submission, false);
    const auto queuedEnable = edits.SetSubmissionEnabled(owner, submission, true);
    manager->m_CurrentBehavior = previous;
    ASSERT_TRUE(queuedDisable) << queuedDisable.Message;
    ASSERT_TRUE(queuedEnable) << queuedEnable.Message;
    ASSERT_TRUE(edits.ProcessFrame());
    Installations::InstalledEdit after;
    ASSERT_TRUE(edits.FindInstallation(owner, submission, Issue(graph), 1, after));
    EXPECT_EQ(after.Value.Id, before.Value.Id);
    EXPECT_EQ(after.Value.Revision, before.Value.Revision);

    foreignParent = MakeGraph("foreign parent");
    ASSERT_NE(foreignParent, nullptr);
    Engine::SetParentId(energy, foreignParent);
    const auto disabled = edits.SetSubmissionEnabled(owner, submission, false);
    Engine::SetParentId(energy, nullptr);
    EXPECT_EQ(disabled.Code, Error::RevertConflict);
    ASSERT_TRUE(edits.ReadSubmission(owner, submission, info));
    EXPECT_FALSE(info.RequestedEnabled);
    EXPECT_EQ(info.RestoreFailure.Code, Error::RevertConflict);

    ASSERT_TRUE(edits.SetSubmissionEnabled(owner, submission, false));
    EXPECT_EQ(graph->GetSubBehaviorCount(), 0);
    EXPECT_EQ(energy->GetSubBehaviorCount(), 0);
    ASSERT_TRUE(edits.ReadSubmission(owner, submission, info));
    EXPECT_EQ(info.State, Installations::SubmissionState::Disabled);
    ASSERT_TRUE(edits.SetSubmissionEnabled(owner, submission, true));
    ASSERT_TRUE(edits.ProcessFrame());
    ASSERT_TRUE(edits.FindInstallation(owner, submission, Issue(graph), 1, after));
    EXPECT_NE(after.Value.Id, before.Value.Id);
    EXPECT_EQ(energy->GetSubBehaviorCount(), 1);
    EXPECT_TRUE(edits.CloseSubmission(owner, submission));
}

TEST_F(BehaviorTransactionFailure, SubmissionRetriesOnlyMissingScriptAndRestoresFailedReplacement) {
    Runtime runtime(context, Issue);
    auto source = MakeCKGraphSource(context, runtime, Issue);
    Installations edits(context, runtime, nullptr, *source,
        [&](const ObjectRef &ref) { return context->GetObject(ref.Slot); }, Issue);
    const SessionOwner owner{"mod", 1};
    auto *energy = MakeGraph("energy");
    ASSERT_NE(energy, nullptr);
    ASSERT_TRUE(edits.LoadScript("Gameplay_Ingame", Issue(graph)));
    ASSERT_TRUE(edits.LoadScript("Gameplay_Energy", Issue(energy)));
    auto first = std::make_shared<Program>();
    first->AddGraph("ingame marker");
    auto second = std::make_shared<Program>();
    second->RequireOne(NodePattern("prerequisite"));
    second->AddGraph("energy marker");
    const Installations::Rule ingame{{"Gameplay_Ingame"}, 1, first};
    const Installations::Rule energyRule{{"Gameplay_Energy"}, 2, second};
    std::uintptr_t submission = 0;
    ASSERT_TRUE(edits.SubmitEdit(owner, "overclock retry", false, {}, {ingame, energyRule}, submission));
    EXPECT_FALSE(edits.ProcessFrame());
    Installations::SubmissionInfo info;
    ASSERT_TRUE(edits.ReadSubmission(owner, submission, info));
    EXPECT_EQ(info.State, Installations::SubmissionState::Partial);
    EXPECT_NE(info.ApplyFailure.Code, Error::None);
    Installations::InstalledEdit before;
    ASSERT_TRUE(edits.FindInstallation(owner, submission, Issue(graph), 1, before));
    ASSERT_EQ(energy->GetSubBehaviorCount(), 0);

    auto *prerequisite = MakeGraph("prerequisite");
    ASSERT_NE(prerequisite, nullptr);
    ASSERT_EQ(energy->AddSubBehavior(prerequisite), CK_OK);
    ASSERT_TRUE(edits.SetSubmissionEnabled(owner, submission, true));
    ASSERT_TRUE(edits.ProcessFrame());
    ASSERT_EQ(energy->GetSubBehaviorCount(), 2);
    auto invalid = std::make_shared<Program>();
    invalid->RequireOne(NodePattern("missing"));
    const Installations::Rule replacement{{"Gameplay_Energy"}, 4, invalid};
    EXPECT_FALSE(edits.ReplaceSubmission(owner, submission, {},
        {{{"Gameplay_Ingame"}, 3, first}, replacement}));
    ASSERT_TRUE(edits.ReadSubmission(owner, submission, info));
    EXPECT_NE(info.ApplyFailure.Code, Error::None);
    EXPECT_EQ(info.RestoreFailure.Code, Error::None);
    Installations::InstalledEdit after;
    ASSERT_TRUE(edits.FindInstallation(owner, submission, Issue(graph), 1, after));
    EXPECT_EQ(before.Value.Id, after.Value.Id);
    EXPECT_EQ(energy->GetSubBehaviorCount(), 2);
    EXPECT_TRUE(edits.CloseSubmission(owner, submission));
    EXPECT_EQ(energy->GetSubBehaviorCount(), 1);
}
TEST_F(BehaviorTransactionFailure, DeferredReplacementUpdatesRetainedGraphAndScriptLocals) {
    Runtime runtime(context, Issue);
    auto source = MakeCKGraphSource(context, runtime, Issue);
    Installations edits(context, runtime, nullptr, *source,
        [&](const ObjectRef &ref) { return context->GetObject(ref.Slot); }, Issue);
    const SessionOwner owner{"mod", 1};
    ASSERT_TRUE(edits.LoadScript("target", Issue(graph)));
    auto *other = MakeGraph("other");
    ASSERT_NE(other, nullptr);
    ASSERT_TRUE(edits.LoadScript("other", Issue(other)));
    auto invalid = std::make_shared<Program>();
    invalid->RequireOne(NodePattern("missing"));
    auto body = std::make_shared<Program>();
    const Port local = body->AppendLocal(body->Graph(), "input", CKPGUID_INT);
    body->Bind(local, Value::From(CKPGUID_INT, 7));
    const auto symbols = [&](std::uint64_t binding) {
        return Installations::SymbolMap{
            {{binding, RootGraphScope, 2}, {Installations::SymbolKind::Port, {}, local}}};
    };
    for (bool script : {false, true}) {
        SCOPED_TRACE(script);
        std::uintptr_t id = 0;
        const auto submit = [&](std::uint64_t binding, bool fail = false) {
            std::vector<Installations::Target> targets;
            std::vector<Installations::Rule> rules;
            if (script)
                rules.push_back({{"target"}, binding, body, symbols(binding)});
            else
                targets.push_back({Issue(graph), 0, binding, body, symbols(binding)});
            if (fail) {
                if (script)
                    rules.push_back({{"other"}, binding + 1, invalid});
                else
                    targets.push_back({Issue(other), 0, binding + 1, invalid});
            }
            return id ? edits.ReplaceSubmission(owner, id, targets, rules)
                      : edits.SubmitEdit(owner, "input", false, targets, rules, id);
        };
        ASSERT_TRUE(submit(1));
        ASSERT_TRUE(edits.ProcessFrame());
        ASSERT_EQ(graph->GetLocalParameterCount(), 1);
        auto *original = graph->GetLocalParameter(0);
        auto *manager = context->GetBehaviorManager();
        auto *previous = std::exchange(manager->m_CurrentBehavior, graph);
        const Status replaced = submit(2);
        const Installations::PortQuery query{2, RootGraphScope, 2};
        const Status first = edits.SetInputs(owner, id, {&query, 1}, Value::From(CKPGUID_INT, 11));
        const Status updated = edits.SetInputs(owner, id, {&query, 1}, Value::From(CKPGUID_INT, 42));
        manager->m_CurrentBehavior = previous;
        ASSERT_TRUE(replaced) << replaced.Message;
        ASSERT_TRUE(first) << first.Message;
        ASSERT_TRUE(updated) << updated.Message;
        ASSERT_TRUE(edits.ProcessFrame());
        EXPECT_EQ(graph->GetLocalParameter(0), original);
        int value = 0;
        ASSERT_EQ(graph->GetLocalParameterValue(0, &value), CK_OK);
        EXPECT_EQ(value, 42);

        // A failed suffix must leave the earlier binding and its value intact.
        previous = std::exchange(manager->m_CurrentBehavior, graph);
        const Status queued = submit(3, true);
        const Installations::PortQuery rejected{3, RootGraphScope, 2};
        const Status changed = edits.SetInputs(owner, id, {&rejected, 1}, Value::From(CKPGUID_INT, 99));
        manager->m_CurrentBehavior = previous;
        ASSERT_TRUE(queued) << queued.Message;
        ASSERT_TRUE(changed) << changed.Message;
        edits.ProcessFrame();
        Installations::SubmissionInfo info;
        ASSERT_TRUE(edits.ReadSubmission(owner, id, info));
        EXPECT_NE(info.ApplyFailure.Code, Error::None);
        EXPECT_EQ(graph->GetLocalParameter(0), original);
        ASSERT_EQ(graph->GetLocalParameterValue(0, &value), CK_OK);
        EXPECT_EQ(value, 42);
        ASSERT_TRUE(edits.SetSubmissionEnabled(owner, id, false));
        ASSERT_TRUE(edits.SetSubmissionEnabled(owner, id, true));
        ASSERT_TRUE(edits.ProcessFrame());
        ASSERT_EQ(graph->GetLocalParameterValue(0, &value), CK_OK);
        EXPECT_EQ(value, 42);
        ASSERT_TRUE(edits.CloseSubmission(owner, id));
    }
}
} // namespace
