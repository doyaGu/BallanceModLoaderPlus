#include "BML/Engine.hpp"
#include "Behavior/Graph.h"
#include "Behavior/Install/Installations.h"
#include "Behavior/Sessions.h"
#include "Engine/Text.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace BML::Behavior::Internal;

class BehaviorLiveAccessTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(CKStartUp(), CK_OK);
        ASSERT_EQ(CKCreateContext(&context, nullptr, 0,
                                  CK_CONFIG_DISABLEDINPUT | CK_CONFIG_DISABLEDSOUND),
                  CK_OK);
        runtime = std::make_unique<Runtime>(context, Issue);
        auto source = MakeCKGraphSource(context, *runtime, Issue);
        graphSource = source.get();
        sessions = std::make_unique<Sessions>(*runtime, nullptr, std::move(source));
        ASSERT_NE(sessions->RegisterOwner("mod.live"), 0u);
        ASSERT_TRUE(sessions->OpenSession("mod.live", sessionId));
        ASSERT_NE(sessionId, 0u);
    }

    void TearDown() override {
        if (sessions && sessionId)
            sessions->CloseSession(sessionId);
        sessions.reset();
        graphSource = nullptr;
        runtime.reset();
        if (context)
            CKCloseContext(context);
        CKShutdown();
    }

    CKBehavior *MakeGraph(const char *name) {
        auto *node = CKBehavior::Cast(
            context->CreateObject(CKCID_BEHAVIOR, const_cast<char *>(name)));
        if (node)
            node->UseGraph();
        return node;
    }

    CKBehavior *MakeFunction(const char *name) {
        auto *node = CKBehavior::Cast(
            context->CreateObject(CKCID_BEHAVIOR, const_cast<char *>(name)));
        if (node)
            node->UseFunction();
        return node;
    }

    std::uint64_t CurrentLayout(CKBehavior *node) {
        Layout layout;
        Status status = sessions->ReadNodeLayout(sessionId, node, layout);
        EXPECT_TRUE(status) << status.Message;
        return layout.Generation;
    }

    static ObjectRef Issue(const void *object) {
        if (!object)
            return {};
        auto *native = static_cast<const CKObject *>(object);
        return {1, static_cast<std::uint32_t>(const_cast<CKObject *>(native)->GetID()), 1};
    }

    CKContext *context = nullptr;
    std::unique_ptr<Runtime> runtime;
    GraphSource *graphSource = nullptr;
    std::unique_ptr<Sessions> sessions;
    std::uintptr_t sessionId = 0;
};

TEST_F(BehaviorLiveAccessTest, ReadNodeStateReportsActiveBitsHighPortIndicesAndGuards) {
    CKBehavior *node = MakeFunction("ManyPorts");
    ASSERT_NE(node, nullptr);
    for (int i = 0; i < 70; ++i) {
        const std::string inName = "In" + std::to_string(i);
        const std::string outName = "Out" + std::to_string(i);
        ASSERT_GE(node->AddInput(const_cast<char *>(inName.c_str())), 0);
        ASSERT_GE(node->AddOutput(const_cast<char *>(outName.c_str())), 0);
    }

    node->Activate(TRUE);
    node->ActivateInput(0, TRUE);
    node->ActivateInput(5, TRUE);
    node->ActivateInput(68, TRUE);
    node->ActivateOutput(1, TRUE);
    node->ActivateOutput(69, TRUE);

    const std::uint64_t gen = CurrentLayout(node);
    LiveNodeState state;
    ASSERT_TRUE(sessions->ReadNodeState(sessionId, node, gen, std::nullopt, state));
    EXPECT_TRUE(state.Active);
    EXPECT_EQ(state.InputCount, 70u);
    EXPECT_EQ(state.OutputCount, 70u);
    EXPECT_EQ(state.ActiveInputsMask, (std::uint64_t{1} << 0) | (std::uint64_t{1} << 5));
    EXPECT_EQ(state.ActiveOutputsMask, (std::uint64_t{1} << 1));
    EXPECT_EQ(state.LayoutGeneration, gen);
    EXPECT_FALSE(state.QuerySlotActive);

    // Whole-node state read allows expectedLayoutGeneration == 0 (script handles).
    ASSERT_TRUE(sessions->ReadNodeState(sessionId, node, 0, std::nullopt, state));
    EXPECT_TRUE(state.Active);

    // Exact query works beyond the 64-bit mask cap.
    ASSERT_TRUE(sessions->ReadNodeState(
        sessionId, node, gen, PortQuery{SlotKind::Input, 68}, state));
    EXPECT_TRUE(state.QuerySlotActive);
    ASSERT_TRUE(sessions->ReadNodeState(
        sessionId, node, gen, PortQuery{SlotKind::Input, 67}, state));
    EXPECT_FALSE(state.QuerySlotActive);
    ASSERT_TRUE(sessions->ReadNodeState(
        sessionId, node, gen, PortQuery{SlotKind::Output, 69}, state));
    EXPECT_TRUE(state.QuerySlotActive);

    // Indexed port query requires a non-zero layout generation.
    Status zeroGenIndexed = sessions->ReadNodeState(
        sessionId, node, 0, PortQuery{SlotKind::Output, 1}, state);
    EXPECT_FALSE(zeroGenIndexed);
    EXPECT_EQ(zeroGenIndexed.Code, Error::InvalidArgument);

    // Out-of-bounds query index fails with SlotNotFound.
    Status oob = sessions->ReadNodeState(
        sessionId, node, gen, PortQuery{SlotKind::Output, 70}, state);
    EXPECT_FALSE(oob);
    EXPECT_EQ(oob.Code, Error::SlotNotFound);

    // Stale layout generation fails with StaleLayout.
    Status staleGen = sessions->ReadNodeState(sessionId, node, gen + 1, std::nullopt, state);
    EXPECT_FALSE(staleGen);
    EXPECT_EQ(staleGen.Code, Error::StaleLayout);

    // Wrong thread is rejected before touching CK2.
    Status threadStatus;
    std::thread worker([&]() {
        LiveNodeState workerState;
        threadStatus = sessions->ReadNodeState(
            sessionId, node, gen, std::nullopt, workerState);
    });
    worker.join();
    EXPECT_FALSE(threadStatus);
    EXPECT_EQ(threadStatus.Code, Error::WrongThread);

    // Deleted node is rejected cleanly.
    ASSERT_EQ(context->DestroyObject(node), CK_OK);
    Status deleted = sessions->ReadNodeState(sessionId, node, 0, std::nullopt, state);
    EXPECT_FALSE(deleted);
    EXPECT_EQ(deleted.Code, Error::InvalidState);
}

TEST_F(BehaviorLiveAccessTest, ActivateNodeSupportsInputParentAndSceneScriptReset) {
    CKBehavior *parent = MakeGraph("New Ball");
    CKBehavior *child = MakeFunction("physicalize new Ball");
    ASSERT_NE(parent, nullptr);
    ASSERT_NE(child, nullptr);
    ASSERT_GE(child->AddInput(const_cast<char *>("In")), 0);
    ASSERT_EQ(parent->AddSubBehavior(child), CK_OK);
    parent->Activate(FALSE);
    child->Activate(FALSE);
    child->ActivateInput(0, FALSE);

    const std::uint64_t childGen = CurrentLayout(child);
    ActivateRequest req;
    req.LayoutGeneration = childGen;
    req.InputIndex = 0;
    req.ActivateNode = true;
    req.ActivateParent = true;
    ASSERT_TRUE(sessions->ActivateNode(sessionId, child, req));
    EXPECT_TRUE(child->IsInputActive(0));
    EXPECT_TRUE(child->IsActive());
    EXPECT_TRUE(parent->IsActive());

    // Even when a parent graph has flags == 0 (never executed; Activate(TRUE)
    // triggers CKBehavior::Reset() internally), activating child + input + parent
    // must leave parent, child, and child's input 0 all active.
    CKBehavior *freshParent = MakeGraph("FreshParent");
    CKBehavior *freshChild = MakeFunction("FreshChild");
    ASSERT_NE(freshParent, nullptr);
    ASSERT_NE(freshChild, nullptr);
    freshParent->Activate(FALSE);
    freshParent->SetFlags(static_cast<CK_BEHAVIOR_FLAGS>(0));
    ASSERT_GE(freshChild->AddInput(const_cast<char *>("In")), 0);
    freshChild->Activate(FALSE);
    freshChild->SetFlags(static_cast<CK_BEHAVIOR_FLAGS>(0));
    ASSERT_EQ(freshParent->AddSubBehavior(freshChild), CK_OK);
    ActivateRequest freshReq;
    freshReq.LayoutGeneration = CurrentLayout(freshChild);
    freshReq.InputIndex = 0;
    freshReq.ActivateNode = true;
    freshReq.ActivateParent = true;
    ASSERT_TRUE(sessions->ActivateNode(sessionId, freshChild, freshReq));
    EXPECT_TRUE(freshParent->IsActive());
    EXPECT_TRUE(freshChild->IsActive());
    EXPECT_TRUE(freshChild->IsInputActive(0));

    // Out-of-bounds input index fails without mutating activity.
    child->Activate(FALSE);
    ActivateRequest badInput;
    badInput.LayoutGeneration = childGen;
    badInput.InputIndex = 3;
    badInput.ActivateNode = true;
    Status badInputStatus = sessions->ActivateNode(sessionId, child, badInput);
    EXPECT_FALSE(badInputStatus);
    EXPECT_EQ(badInputStatus.Code, Error::SlotNotFound);
    EXPECT_FALSE(child->IsActive());

    // ActivateParent on a root node without parent fails.
    ActivateRequest noParent;
    noParent.ActivateParent = true;
    Status noParentStatus = sessions->ActivateNode(sessionId, parent, noParent);
    EXPECT_FALSE(noParentStatus);
    EXPECT_EQ(noParentStatus.Code, Error::InvalidState);

    // ActivateSceneReset requires a top-level script and a current scene.
    auto *level = CKLevel::Cast(context->CreateObject(CKCID_LEVEL, const_cast<char *>("Level")));
    auto *scene = CKScene::Cast(context->CreateObject(CKCID_SCENE, const_cast<char *>("Scene")));
    auto *owner = CKBeObject::Cast(
        context->CreateObject(CKCID_BEOBJECT, const_cast<char *>("Owner")));
    CKBehavior *script = MakeGraph("Gameplay_SectorManager");
    ASSERT_NE(level, nullptr);
    ASSERT_NE(scene, nullptr);
    ASSERT_NE(owner, nullptr);
    ASSERT_NE(script, nullptr);
    script->SetType(CKBEHAVIORTYPE_SCRIPT);
    context->SetCurrentLevel(level);
    level->AddScene(scene);
    owner->AddScript(script);
    scene->AddObjectToScene(owner);
    scene->AddObjectToScene(script);
    scene->Activate(owner, TRUE);
    ASSERT_EQ(level->LaunchScene(scene), CK_OK);
    context->Play();
    scene->DeActivate(script);
    script->Activate(FALSE);

    // Non-script node rejects ActivateSceneReset.
    ActivateRequest nonScriptReset;
    nonScriptReset.ActivateSceneReset = true;
    Status nonScriptStatus = sessions->ActivateNode(sessionId, child, nonScriptReset);
    EXPECT_FALSE(nonScriptStatus);
    EXPECT_EQ(nonScriptStatus.Code, Error::InvalidState);

    ActivateRequest scriptReset;
    scriptReset.ActivateSceneReset = true;
    EXPECT_FALSE(scene->IsObjectActive(script));
    ASSERT_TRUE(sessions->ActivateNode(sessionId, script, scriptReset));
    EXPECT_TRUE(scene->IsObjectActive(script));
    context->Pause();
}

TEST_F(BehaviorLiveAccessTest, ReadAndWriteSlotValueRespectsSourcesPropagationAndGuards) {
    CKBehavior *parent = MakeGraph("Parent");
    CKBehavior *node = MakeFunction("Worker");
    ASSERT_NE(parent, nullptr);
    ASSERT_NE(node, nullptr);
    ASSERT_EQ(parent->AddSubBehavior(node), CK_OK);

    // Parent owns a shared input parameter backed by a local float.
    CKParameterIn *parentPin = parent->CreateInputParameter(
        const_cast<char *>("Speed"), CKPGUID_FLOAT);
    CKParameterLocal *parentLocal = parent->CreateLocalParameter(
        const_cast<char *>("SpeedStore"), CKPGUID_FLOAT);
    ASSERT_NE(parentPin, nullptr);
    ASSERT_NE(parentLocal, nullptr);
    float initialSpeed = 12.5f;
    ASSERT_EQ(parentLocal->SetValue(&initialSpeed, sizeof(initialSpeed)), CK_OK);
    ASSERT_EQ(parentPin->SetDirectSource(parentLocal), CK_OK);

    // Worker has:
    // - Pin 0: direct string local ("Trafo")
    // - Pin 1: shared source from parentPin (no direct source!)
    // - Pin 2: direct source from a CKParameterOperation output (write must be rejected)
    // - Pout 0: int output with destination local ("CurSector")
    // - Local 0: key parameter (CKPGUID_KEY)
    // - Target: CK3dEntity object parameter
    CKParameterIn *pinDirect = node->CreateInputParameter(
        const_cast<char *>("Trafo"), CKPGUID_STRING);
    CKParameterLocal *trafoLocal = parent->CreateLocalParameter(
        const_cast<char *>("TrafoStore"), CKPGUID_STRING);
    ASSERT_NE(pinDirect, nullptr);
    ASSERT_NE(trafoLocal, nullptr);
    ASSERT_EQ(trafoLocal->SetStringValue(const_cast<char *>("wood")), CK_OK);
    ASSERT_EQ(pinDirect->SetDirectSource(trafoLocal), CK_OK);

    CKParameterIn *pinShared = node->CreateInputParameter(
        const_cast<char *>("SharedSpeed"), CKPGUID_FLOAT);
    ASSERT_NE(pinShared, nullptr);
    ASSERT_EQ(pinShared->ShareSourceWith(parentPin), CK_OK);

    CKParameterOperation *op = context->CreateCKParameterOperation(
        const_cast<char *>("Op"), CKGUID(0x219f2989, 0x0f02700b),
        CKPGUID_INT, CKPGUID_INT, CKPGUID_INT);
    ASSERT_NE(op, nullptr);
    ASSERT_NE(op->GetOutParameter(), nullptr);
    int opVal = 99;
    ASSERT_EQ(op->GetOutParameter()->SetValue(&opVal, sizeof(opVal)), CK_OK);
    CKParameterIn *pinOp = node->CreateInputParameter(
        const_cast<char *>("Computed"), CKPGUID_INT);
    ASSERT_NE(pinOp, nullptr);
    ASSERT_EQ(pinOp->SetDirectSource(op->GetOutParameter()), CK_OK);

    CKParameterOut *pout = node->CreateOutputParameter(
        const_cast<char *>("SectorOut"), CKPGUID_INT);
    CKParameterLocal *destLocal = parent->CreateLocalParameter(
        const_cast<char *>("CurSector"), CKPGUID_INT);
    ASSERT_NE(pout, nullptr);
    ASSERT_NE(destLocal, nullptr);
    int sector = 2;
    ASSERT_EQ(pout->SetValue(&sector, sizeof(sector)), CK_OK);
    ASSERT_EQ(destLocal->SetValue(&sector, sizeof(sector)), CK_OK);
    ASSERT_EQ(pout->AddDestination(destLocal, FALSE), CK_OK);

    // Ensure CKPGUID_KEY is registered even when the headless context omits the input plugin.
    if (CKParameterManager *pm = context->GetParameterManager();
        pm && !pm->GetParameterTypeDescription(CKPGUID_KEY)) {
        const CKParameterTypeDesc *intDesc = pm->GetParameterTypeDescription(CKPGUID_INT);
        ASSERT_NE(intDesc, nullptr);
        CKParameterTypeDesc keyDesc = *intDesc;
        keyDesc.Guid = CKPGUID_KEY;
        keyDesc.DerivedFrom = CKPGUID_INT;
        keyDesc.TypeName = const_cast<char *>("Key");
        pm->RegisterParameterType(&keyDesc);
    }

    CKParameterLocal *keyLocal = node->CreateLocalParameter(
        const_cast<char *>("KeySlot"), CKPGUID_KEY);
    ASSERT_NE(keyLocal, nullptr);
    int keyVal = CKKEY_W;
    ASSERT_EQ(keyLocal->SetValue(&keyVal, sizeof(keyVal)), CK_OK);

    auto *entity = CKBeObject::Cast(
        context->CreateObject(CKCID_BEOBJECT, const_cast<char *>("Ball")));
    auto *dataArray = CKDataArray::Cast(
        context->CreateObject(CKCID_DATAARRAY, const_cast<char *>("NotEntity")));
    ASSERT_NE(entity, nullptr);
    ASSERT_NE(dataArray, nullptr);
    node->SetFlags(static_cast<CK_BEHAVIOR_FLAGS>(node->GetFlags() | CKBEHAVIOR_TARGETABLE));
    node->SetCompatibleClassID(CKCID_BEOBJECT);
    node->UseTarget(TRUE);
    ASSERT_NE(node->GetTargetParameter(), nullptr);
    CKParameterLocal *targetLocal = parent->CreateLocalParameter(
        const_cast<char *>("TargetStore"), CKPGUID_BEOBJECT);
    ASSERT_NE(targetLocal, nullptr);
    CK_ID entityId = entity->GetID();
    ASSERT_EQ(targetLocal->SetValue(&entityId, sizeof(entityId)), CK_OK);
    ASSERT_EQ(node->GetTargetParameter()->SetDirectSource(targetLocal), CK_OK);

    const std::uint64_t gen = CurrentLayout(node);

    // 1. Pin 0 Direct read & write string.
    GraphValue read;
    ASSERT_TRUE(sessions->ReadSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::InputParameter, 0), SlotSource::Direct, -1},
        read));
    EXPECT_EQ(read.State, ValueState::Available);
    EXPECT_EQ(read.Relation, ValueRelation::Direct);
    EXPECT_EQ(std::get<std::string>(read.Data), "wood");

    ASSERT_TRUE(sessions->WriteSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::InputParameter, 0), SlotSource::Direct, -1},
        false, Parameter::Binding(Value::String("paper"))));
    EXPECT_STREQ(static_cast<const char *>(trafoLocal->GetReadDataPtr(FALSE)), "paper");

    // 2. Pin 1 Shared: Direct yields Indeterminate on read and SourceInvalid on write,
    // while Shared and Real resolve parentLocal.
    ASSERT_TRUE(sessions->ReadSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::InputParameter, 1), SlotSource::Direct, -1},
        read));
    EXPECT_EQ(read.State, ValueState::Indeterminate);

    Status directWriteErr = sessions->WriteSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::InputParameter, 1), SlotSource::Direct, -1},
        false, Parameter::Binding(Value::From(CKPGUID_FLOAT, 1.0f)));
    EXPECT_FALSE(directWriteErr);

    ASSERT_TRUE(sessions->ReadSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::InputParameter, 1), SlotSource::Shared, -1},
        read));
    EXPECT_EQ(read.State, ValueState::Available);
    EXPECT_FLOAT_EQ(std::get<float>(read.Data), 12.5f);

    ASSERT_TRUE(sessions->WriteSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::InputParameter, 1), SlotSource::Real, -1},
        false, Parameter::Binding(Value::From(CKPGUID_FLOAT, 25.0f))));
    float updatedSpeed = 0.0f;
    ASSERT_EQ(parentLocal->GetValue(&updatedSpeed), CK_OK);
    EXPECT_FLOAT_EQ(updatedSpeed, 25.0f);

    // 3. Pin 2 backed by CKParameterOperation rejects writes with zero mutation.
    Status opWriteErr = sessions->WriteSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::InputParameter, 2), SlotSource::Real, -1},
        false, Parameter::Binding(Value::From(CKPGUID_INT, std::int32_t{123})));
    EXPECT_FALSE(opWriteErr);
    EXPECT_EQ(opWriteErr.Code, Error::SourceConflict);
    int opValAfter = 0;
    ASSERT_EQ(op->GetOutParameter()->GetValue(&opValAfter), CK_OK);
    EXPECT_EQ(opValAfter, 99);

    // 4. Pout Destination(0) read/write and out-of-bounds rejection.
    ASSERT_TRUE(sessions->ReadSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::OutputParameter, 0), SlotSource::Destination, 0},
        read));
    EXPECT_EQ(read.State, ValueState::Available);
    EXPECT_EQ(std::get<std::int32_t>(read.Data), 2);

    ASSERT_TRUE(sessions->WriteSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::OutputParameter, 0), SlotSource::Destination, 0},
        false, Parameter::Binding(Value::From(CKPGUID_INT, std::int32_t{4}))));
    int destAfter = 0;
    ASSERT_EQ(destLocal->GetValue(&destAfter), CK_OK);
    EXPECT_EQ(destAfter, 4);

    Status oobDest = sessions->ReadSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::OutputParameter, 0), SlotSource::Destination, 5},
        read);
    EXPECT_FALSE(oobDest);
    EXPECT_EQ(oobDest.Code, Error::SlotNotFound);

    // 5. Pout non-propagating write updates Pout without modifying destLocal,
    // and keeps destinations connected; propagating write pushes to destLocal.
    ASSERT_TRUE(sessions->WriteSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::OutputParameter, 0), SlotSource::Real, -1},
        false, Parameter::Binding(Value::From(CKPGUID_INT, std::int32_t{10}))));
    int poutVal = 0;
    ASSERT_EQ(pout->GetValue(&poutVal), CK_OK);
    ASSERT_EQ(destLocal->GetValue(&destAfter), CK_OK);
    EXPECT_EQ(poutVal, 10);
    EXPECT_EQ(destAfter, 4);
    EXPECT_EQ(pout->GetDestinationCount(), 1);
    EXPECT_EQ(pout->GetDestination(0), destLocal);

    ASSERT_TRUE(sessions->WriteSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::OutputParameter, 0), SlotSource::Real, -1},
        true, Parameter::Binding(Value::From(CKPGUID_INT, std::int32_t{11}))));
    ASSERT_EQ(pout->GetValue(&poutVal), CK_OK);
    ASSERT_EQ(destLocal->GetValue(&destAfter), CK_OK);
    EXPECT_EQ(poutVal, 11);
    EXPECT_EQ(destAfter, 11);

    // 6. Local CKPGUID_KEY read/write and type mismatch zero-mutation.
    ASSERT_TRUE(sessions->WriteSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::Local, 0), SlotSource::Real, -1},
        false, Parameter::Binding(Value::From(CKPGUID_KEY, std::int32_t{CKKEY_SPACE}))));
    int keyAfter = 0;
    ASSERT_EQ(keyLocal->GetValue(&keyAfter), CK_OK);
    EXPECT_EQ(keyAfter, CKKEY_SPACE);

    Status typeMismatch = sessions->WriteSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::Local, 0), SlotSource::Real, -1},
        false, Parameter::Binding(Value::From(CKPGUID_FLOAT, 1.5f)));
    EXPECT_FALSE(typeMismatch);
    EXPECT_EQ(typeMismatch.Code, Error::TypeMismatch);
    ASSERT_EQ(keyLocal->GetValue(&keyAfter), CK_OK);
    EXPECT_EQ(keyAfter, CKKEY_SPACE);

    // 7. Target ObjectRef class mismatch rejects with zero mutation.
    auto *group = CKGroup::Cast(
        context->CreateObject(CKCID_GROUP, const_cast<char *>("GroupObj")));
    ASSERT_NE(group, nullptr);
    CKParameterLocal *groupTargetLocal = parent->CreateLocalParameter(
        const_cast<char *>("GroupTargetStore"), CKPGUID_GROUP);
    ASSERT_NE(groupTargetLocal, nullptr);
    CK_ID groupId = group->GetID();
    ASSERT_EQ(groupTargetLocal->SetValue(&groupId, sizeof(groupId)), CK_OK);
    ASSERT_EQ(node->GetTargetParameter()->SetDirectSource(groupTargetLocal), CK_OK);

    Status wrongClass = sessions->WriteSlotValue(
        sessionId, node,
        SlotTarget{gen, Slot::At(SlotKind::Target, 0), SlotSource::Direct, -1},
        false, Parameter::Binding::Object(CKPGUID_DATAARRAY, dataArray));
    EXPECT_FALSE(wrongClass);
    EXPECT_EQ(groupTargetLocal->GetValueObject(FALSE), group);
}

TEST_F(BehaviorLiveAccessTest, ScopedLoadWindowAppliesSubtreeSynchronouslyWhileExecutingGraphDefers) {
    Installations edits(
        context, *runtime, nullptr, *graphSource,
        [&](const ObjectRef &ref) { return context->GetObject(ref.Slot); }, Issue);

    CKBehavior *executingGraph = MakeGraph("LoaderBB");
    CKBehavior *loadedScript = MakeGraph("Gameplay_Ingame");
    CKBehavior *subGraph = MakeGraph("Ball Navigation");
    ASSERT_NE(executingGraph, nullptr);
    ASSERT_NE(loadedScript, nullptr);
    ASSERT_NE(subGraph, nullptr);
    ASSERT_EQ(loadedScript->AddSubBehavior(subGraph), CK_OK);
    loadedScript->Activate(FALSE);
    subGraph->Activate(FALSE);

    auto *manager = context->GetBehaviorManager();
    ASSERT_NE(manager, nullptr);
    CKBehavior *previousCurrent = manager->m_CurrentBehavior;
    manager->m_CurrentBehavior = executingGraph;

    SessionOwner owner{"mod.loadwindow", 1};

    // Inside EnterLoadWindow(loadedScript), editing subGraph applies synchronously
    // and immediate SetInputs succeeds without Busy.
    std::uintptr_t subSubmission = 0;
    std::uintptr_t execSubmission = 0;
    {
        auto window = edits.EnterLoadWindow(loadedScript);

        auto program = std::make_shared<Program>();
        const Port localPort = program->AppendLocal(program->Graph(), "Force", CKPGUID_FLOAT);
        program->Bind(localPort, Parameter::Binding(Value::From(CKPGUID_FLOAT, 10.0f)));

        Installations::Target subTarget;
        subTarget.Graph = Issue(subGraph);
        subTarget.Body = program;
        subTarget.Binding = 1;
        subTarget.Values = std::make_shared<Installations::Inputs>();
        subTarget.Symbols[{1, RootGraphScope, 10}] = {
            Installations::SymbolKind::Port, {}, localPort};
        ASSERT_TRUE(edits.SubmitEdit(owner, "sub-sync", false, {subTarget}, {}, subSubmission));

        Installations::SubmissionInfo subInfo;
        ASSERT_TRUE(edits.ReadSubmission(owner, subSubmission, subInfo));
        EXPECT_EQ(subInfo.State, Installations::SubmissionState::Applied);
        ASSERT_EQ(subGraph->GetLocalParameterCount(), 1);

        // Immediate SetInputs succeeds synchronously inside the load window.
        Installations::PortQuery query;
        query.Binding = 1;
        query.Scope = RootGraphScope;
        query.Handle = 10;
        ASSERT_TRUE(edits.SetInputs(
            owner, subSubmission, std::span<const Installations::PortQuery>(&query, 1),
            Parameter::Binding(Value::From(CKPGUID_FLOAT, 90.0f))));
        float forceVal = 0.0f;
        ASSERT_EQ(subGraph->GetLocalParameter(0)->GetValue(&forceVal), CK_OK);
        EXPECT_FLOAT_EQ(forceVal, 90.0f);

        // An edit targeting executingGraph (outside loadedScript) MUST remain deferred.
        auto execProgram = std::make_shared<Program>();
        execProgram->AddGraph("DeferredChild");
        Installations::Target execTarget;
        execTarget.Graph = Issue(executingGraph);
        execTarget.Body = execProgram;
        execTarget.Binding = 1;
        ASSERT_TRUE(edits.SubmitEdit(owner, "exec-defer", false, {execTarget}, {}, execSubmission));

        Installations::SubmissionInfo execInfo;
        ASSERT_TRUE(edits.ReadSubmission(owner, execSubmission, execInfo));
        EXPECT_EQ(execInfo.State, Installations::SubmissionState::Pending);
        EXPECT_EQ(executingGraph->GetSubBehaviorCount(), 0);
    }

    // Outside the load window while m_CurrentBehavior is still active, editing
    // loadedScript defers normally.
    std::uintptr_t afterSubmission = 0;
    {
        auto afterProgram = std::make_shared<Program>();
        afterProgram->AddGraph("AfterWindowChild");
        Installations::Target afterTarget;
        afterTarget.Graph = Issue(loadedScript);
        afterTarget.Body = afterProgram;
        afterTarget.Binding = 1;
        ASSERT_TRUE(edits.SubmitEdit(owner, "after-window", false, {afterTarget}, {}, afterSubmission));

        Installations::SubmissionInfo afterInfo;
        ASSERT_TRUE(edits.ReadSubmission(owner, afterSubmission, afterInfo));
        EXPECT_EQ(afterInfo.State, Installations::SubmissionState::Pending);
    }

    // Active loaded script does NOT get a synchronous load window.
    loadedScript->Activate(TRUE);
    std::uintptr_t activeSubmission = 0;
    {
        auto window = edits.EnterLoadWindow(loadedScript);
        auto activeProgram = std::make_shared<Program>();
        activeProgram->AddGraph("ActiveScriptChild");
        Installations::Target activeTarget;
        activeTarget.Graph = Issue(loadedScript);
        activeTarget.Body = activeProgram;
        activeTarget.Binding = 1;
        ASSERT_TRUE(edits.SubmitEdit(owner, "active-defer", false, {activeTarget}, {}, activeSubmission));

        Installations::SubmissionInfo activeInfo;
        ASSERT_TRUE(edits.ReadSubmission(owner, activeSubmission, activeInfo));
        EXPECT_EQ(activeInfo.State, Installations::SubmissionState::Pending);
    }

    manager->m_CurrentBehavior = previousCurrent;
    edits.ProcessFrame();

    // Cleanly close all submissions and verify revert.
    ASSERT_TRUE(edits.CloseSubmission(owner, subSubmission));
    ASSERT_TRUE(edits.CloseSubmission(owner, execSubmission));
    ASSERT_TRUE(edits.CloseSubmission(owner, afterSubmission));
    ASSERT_TRUE(edits.CloseSubmission(owner, activeSubmission));
    EXPECT_EQ(subGraph->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorLiveAccessTest, ScopedLoadWindowSupportsNestedScopeAndHandlesDestroyedScript) {
    Installations edits(
        context, *runtime, nullptr, *graphSource,
        [&](const ObjectRef &ref) { return context->GetObject(ref.Slot); }, Issue);

    CKBehavior *executingGraph = MakeGraph("LoaderBB");
    CKBehavior *loadedScript = MakeGraph("Gameplay_Ingame");
    CKBehavior *subGraph = MakeGraph("Ball Navigation");
    ASSERT_NE(executingGraph, nullptr);
    ASSERT_NE(loadedScript, nullptr);
    ASSERT_NE(subGraph, nullptr);
    ASSERT_EQ(loadedScript->AddSubBehavior(subGraph), CK_OK);
    loadedScript->Activate(FALSE);
    subGraph->Activate(FALSE);

    auto *manager = context->GetBehaviorManager();
    ASSERT_NE(manager, nullptr);
    CKBehavior *previousCurrent = manager->m_CurrentBehavior;
    manager->m_CurrentBehavior = executingGraph;

    SessionOwner owner{"mod.loadwindow.nested", 1};

    // Nested-scope edit authored on loadedScript entering subGraph applies synchronously
    // and accepts immediate SetInputs inside the load window.
    std::uintptr_t nestedSubmission = 0;
    {
        auto window = edits.EnterLoadWindow(loadedScript);

        auto program = std::make_shared<Program>();
        const Node subNode = program->UseNode(Issue(subGraph));
        Program &nested = program->Enter(subNode, 2);
        const Port nestedLocal = nested.AppendLocal(nested.Graph(), "NestedForce", CKPGUID_FLOAT);
        nested.Bind(nestedLocal, Parameter::Binding(Value::From(CKPGUID_FLOAT, 15.0f)));

        Installations::Target target;
        target.Graph = Issue(loadedScript);
        target.Body = program;
        target.Binding = 1;
        target.Values = std::make_shared<Installations::Inputs>();
        target.Symbols[{1, 2, 11}] = {Installations::SymbolKind::Port, {}, nestedLocal};
        ASSERT_TRUE(edits.SubmitEdit(owner, "nested-sync", false, {target}, {}, nestedSubmission));

        Installations::SubmissionInfo info;
        ASSERT_TRUE(edits.ReadSubmission(owner, nestedSubmission, info));
        EXPECT_EQ(info.State, Installations::SubmissionState::Applied);
        ASSERT_EQ(subGraph->GetLocalParameterCount(), 1);

        Installations::PortQuery query;
        query.Binding = 1;
        query.Scope = 2;
        query.Handle = 11;
        ASSERT_TRUE(edits.SetInputs(
            owner, nestedSubmission, std::span<const Installations::PortQuery>(&query, 1),
            Parameter::Binding(Value::From(CKPGUID_FLOAT, 42.0f))));
        float val = 0.0f;
        ASSERT_EQ(subGraph->GetLocalParameter(0)->GetValue(&val), CK_OK);
        EXPECT_FLOAT_EQ(val, 42.0f);
    }

    // Destroying the loaded script while EnterLoadWindow is active must never dereference
    // a dangling CKBehavior* — both when ObjectsToBeDeleted runs and when destroyed directly.
    CKBehavior *doomedNotified = MakeGraph("DoomedNotified");
    CKBehavior *doomedDirect = MakeGraph("DoomedDirect");
    CKBehavior *unrelatedGraph = MakeGraph("UnrelatedGraph");
    ASSERT_NE(doomedNotified, nullptr);
    ASSERT_NE(doomedDirect, nullptr);
    ASSERT_NE(unrelatedGraph, nullptr);
    doomedNotified->Activate(FALSE);
    doomedDirect->Activate(FALSE);
    unrelatedGraph->Activate(FALSE);

    std::uintptr_t deferred1 = 0;
    {
        auto window = edits.EnterLoadWindow(doomedNotified);
        CK_ID doomedId = doomedNotified->GetID();
        edits.ObjectsToBeDeleted(&doomedId, 1, Issue(doomedNotified).Domain);
        ASSERT_EQ(context->DestroyObject(doomedNotified), CK_OK);

        auto prog = std::make_shared<Program>();
        prog->AddGraph("DeferredChild1");
        Installations::Target target;
        target.Graph = Issue(unrelatedGraph);
        target.Body = prog;
        target.Binding = 1;
        ASSERT_TRUE(edits.SubmitEdit(owner, "after-notified-destroy", false, {target}, {}, deferred1));
        Installations::SubmissionInfo info;
        ASSERT_TRUE(edits.ReadSubmission(owner, deferred1, info));
        EXPECT_EQ(info.State, Installations::SubmissionState::Pending);
    }

    std::uintptr_t deferred2 = 0;
    {
        auto window = edits.EnterLoadWindow(doomedDirect);
        ASSERT_EQ(context->DestroyObject(doomedDirect), CK_OK);

        auto prog = std::make_shared<Program>();
        prog->AddGraph("DeferredChild2");
        Installations::Target target;
        target.Graph = Issue(unrelatedGraph);
        target.Body = prog;
        target.Binding = 2;
        ASSERT_TRUE(edits.SubmitEdit(owner, "after-direct-destroy", false, {target}, {}, deferred2));
        Installations::SubmissionInfo info;
        ASSERT_TRUE(edits.ReadSubmission(owner, deferred2, info));
        EXPECT_EQ(info.State, Installations::SubmissionState::Pending);
    }

    manager->m_CurrentBehavior = previousCurrent;
    edits.ProcessFrame();

    ASSERT_TRUE(edits.CloseSubmission(owner, nestedSubmission));
    ASSERT_TRUE(edits.CloseSubmission(owner, deferred1));
    ASSERT_TRUE(edits.CloseSubmission(owner, deferred2));
    EXPECT_EQ(subGraph->GetLocalParameterCount(), 0);
}

TEST_F(BehaviorLiveAccessTest, LayoutDiagnosticsDecodeNativeSlotNames) {
    std::string display = "\xc3\xa9";
    std::string native;
    if (!BML::CKText::EncodeNativeText(display, native)) {
        display = "\xe6\xb5\x8b";
        if (!BML::CKText::EncodeNativeText(display, native))
            GTEST_SKIP() << "Test names are unavailable under the active engine encoding.";
    }
    auto *node = MakeFunction("Worker");
    ASSERT_NE(node, nullptr);
    ASSERT_NE(node->CreateOutputParameter(native.data(), CKPGUID_FLOAT), nullptr);

    LiveLayout live(context, node, node->GetPrototypeGuid(), nullptr);
    SlotInfo info;
    auto named = Slot::Named(SlotKind::OutputParameter, native, CKPGUID_STRING);
    const auto mismatch = live.Resolve(named, info);
    ASSERT_EQ(mismatch.Code, Error::TypeMismatch);
    EXPECT_NE(mismatch.Message.find(display), std::string::npos);

    const auto missing = live.Resolve(Slot::At(SlotKind::OutputParameter, 3), info);
    ASSERT_EQ(missing.Code, Error::SlotNotFound);
    EXPECT_NE(missing.Message.find(display), std::string::npos);
}

TEST_F(BehaviorLiveAccessTest, NonPropagatingWritePreservesDestinationsWhenCopyThrows) {
    auto *node = MakeFunction("Worker");
    ASSERT_NE(node, nullptr);
    auto *output = node->CreateOutputParameter("Out", CKPGUID_INT);
    auto *first = node->CreateLocalParameter("First", CKPGUID_INT);
    auto *second = node->CreateLocalParameter("Second", CKPGUID_INT);
    ASSERT_NE(output, nullptr);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(output->AddDestination(first, FALSE), CK_OK);
    ASSERT_EQ(output->AddDestination(second, FALSE), CK_OK);
    const SlotTarget slot{CurrentLayout(node),
        Slot::At(SlotKind::OutputParameter, 0), SlotSource::Real, -1};

    auto *type = context->GetParameterManager()->GetParameterTypeDescription(CKPGUID_INT);
    ASSERT_NE(type, nullptr);
    const auto originalCopy = type->CopyFunction;
    type->CopyFunction = [](CKParameter *, CKParameter *) {
        throw std::runtime_error("provider copy failure");
    };
    EXPECT_THROW(sessions->WriteSlotValue(sessionId, node, slot, false,
                                        Parameter::Binding::Copy(first)),
                 std::runtime_error);
    type->CopyFunction = originalCopy;
    ASSERT_EQ(output->GetDestinationCount(), 2);
    EXPECT_EQ(output->GetDestination(0), first);
    EXPECT_EQ(output->GetDestination(1), second);
}

TEST_F(BehaviorLiveAccessTest, EngineSetAttributeIntValidatesActualGuidBeforeMutation) {
    CKAttributeManager *am = context->GetAttributeManager();
    ASSERT_NE(am, nullptr);
    const CKAttributeType intAttr = am->RegisterNewAttributeType(
        const_cast<char *>("Coll Detection ID"), CKPGUID_INT);
    const CKAttributeType vecAttr = am->RegisterNewAttributeType(
        const_cast<char *>("Vector Attr"), CKPGUID_VECTOR);
    const CKAttributeType floatAttr = am->RegisterNewAttributeType(
        const_cast<char *>("Scalar Attr"), CKPGUID_FLOAT);
    ASSERT_GE(floatAttr, 0);
    ASSERT_GE(intAttr, 0);
    ASSERT_GE(vecAttr, 0);

    auto *obj = CKBeObject::Cast(
        context->CreateObject(CKCID_BEOBJECT, const_cast<char *>("DualBall")));
    ASSERT_NE(obj, nullptr);

    // Missing attribute name returns NOT_FOUND.
    auto missing = BML::Engine::SetAttributeInt(*context, obj, "Does Not Exist", 1);
    EXPECT_FALSE(missing);
    EXPECT_EQ(missing.Code(), BML_ERROR_NOT_FOUND);

    // Creates and writes int attribute by name.
    ASSERT_TRUE(BML::Engine::SetAttributeInt(*context, obj, "Coll Detection ID", 2));
    ASSERT_TRUE(obj->HasAttribute(intAttr));
    int stored = 0;
    ASSERT_EQ(obj->GetAttributeParameter(intAttr)->GetValue(&stored), CK_OK);
    EXPECT_EQ(stored, 2);

    // Overwrites existing int attribute cleanly by type.
    ASSERT_TRUE(BML::Engine::SetAttributeInt(obj, intAttr, 5));
    ASSERT_EQ(obj->GetAttributeParameter(intAttr)->GetValue(&stored), CK_OK);
    EXPECT_EQ(stored, 5);

    EXPECT_EQ(BML::Engine::SetAttributeInt(obj, floatAttr, 42).Code(),
              BML_ERROR_TYPE_MISMATCH);
    EXPECT_FALSE(obj->HasAttribute(floatAttr));
    obj->GetAttributeParameter(intAttr)->SetGUID(CKPGUID_FLOAT);
    EXPECT_EQ(BML::Engine::SetAttributeInt(obj, intAttr, 42).Code(),
              BML_ERROR_TYPE_MISMATCH);

    // Non-int attribute size is rejected without overwriting stored vector data.
    ASSERT_TRUE(obj->SetAttribute(vecAttr));
    VxVector vec(1.0f, 2.0f, 3.0f);
    ASSERT_EQ(obj->GetAttributeParameter(vecAttr)->SetValue(&vec, sizeof(vec)), CK_OK);
    auto wrongSize = BML::Engine::SetAttributeInt(obj, vecAttr, 42);
    EXPECT_FALSE(wrongSize);
    EXPECT_EQ(wrongSize.Code(), BML_ERROR_TYPE_MISMATCH);
    VxVector vecAfter{};
    ASSERT_EQ(obj->GetAttributeParameter(vecAttr)->GetValue(&vecAfter), CK_OK);
    EXPECT_EQ(vecAfter, vec);
}

} // namespace
