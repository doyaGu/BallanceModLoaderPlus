// CK2 destroys the inline containers of our headless classes.
#ifndef VX_MALLOC
#define VX_MALLOC
#endif
#include "Loader/ModContext.h"
#include "Stub3dClasses.h"
#include "BML/Guids.h"
#include "BML/BB/Logics.hpp"
#include "BML/BB/Physics.hpp"
#include "BML/BB/Messages.hpp"
#include "BML/BB/Objects.hpp"
#include "BML/BB/Force.hpp"
#include "Behavior/Engine/Scope.h"
#include <gtest/gtest.h>
#include <array>
#include <map>
#include <span>
#include <thread>

extern "C" int BML_CDECL BML_GetInterface(const char *id, uint16_t major, const void **out) {
    *out = nullptr;
    if (strcmp(id, BML_BEHAVIOR_INTERFACE_ID))
        return BML_ERROR_NOT_FOUND;
    if (major != BML_BEHAVIOR_INTERFACE_MAJOR)
        return BML_ERROR_VERSION_MISMATCH;
    *out = &BML::BehaviorRuntime::Calls();
    return BML_OK;
}

namespace {
int NoOpBehaviorFn(const CKBehaviorContext &) { return CKBR_OK; }

int StubObjectLoadFn(const CKBehaviorContext &behContext) {
    CKBehavior *beh = behContext.Behavior;
    if (!beh)
        return CKBR_PARAMETERERROR;
    beh->ActivateInput(0, FALSE);
    auto *master = static_cast<char *>(beh->GetInputParameterReadDataPtr(1));
    auto *dummy = behContext.Context->CreateObject(CKCID_3DOBJECT, master && *master ? master : "StubLoaded");
    auto **objects = static_cast<XObjectArray **>(beh->GetOutputParameterWriteDataPtr(0));
    if (!objects || !*objects || !dummy)
        return CKBR_PARAMETERERROR;
    (*objects)->PushBack(dummy->GetID());
    if (CKParameterOut *p1 = beh->GetOutputParameter(1)) {
        CK_ID id = dummy ? dummy->GetID() : 0;
        p1->SetValue(&id, sizeof(id));
    }
    beh->ActivateOutput(0, TRUE);
    return CKBR_OK;
}

CKERROR CreateKeepActiveProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("Keep Active");
    proto->DeclareInput("In");
    proto->DeclareInput("Stop");
    proto->DeclareOutput("Out");
    proto->DeclareOutput("Loop");
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(NoOpBehaviorFn);
    *pproto = proto;
    return CK_OK;
}

CKERROR CreatePerSecondProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("Per Second");
    proto->DeclareInput("In");
    proto->DeclareOutput("Out");
    proto->DeclareInParameter("A", CKPGUID_FLOAT);
    proto->DeclareOutParameter("B", CKPGUID_FLOAT);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction([](const CKBehaviorContext &call) -> int {
        float rate{};
        auto *node = call.Behavior;
        node->ActivateInput(0, FALSE);
        if (node->GetInputParameterValue(0, &rate) != CK_OK)
            return CKBR_PARAMETERERROR;
        float value = rate * (call.DeltaTime * 0.001f);
        node->SetOutputParameterValue(0, &value, sizeof value);
        node->ActivateOutput(0);
        return CKBR_OK;
    });
    *pproto = proto;
    return CK_OK;
}

// A test-only prototype: no Loader dispatch code or service slot knows its GUID.
const CKGUID ProbeId(0x3eb05319, 0x467b9a80);
int probeExecutions;

int ProbeFunction(const CKBehaviorContext &context) {
    auto *node = context.Behavior;
    int value = 0;
    if (node->GetInputParameterValue(0, &value) != CK_OK)
        return CKBR_PARAMETERERROR;
    ++probeExecutions;
    if (node->IsInputActive(0)) {
        node->ActivateInput(0, FALSE);
        if (value < 0)
            return CKBR_ACTIVATENEXTFRAME;
    }
    value *= 2;
    node->SetOutputParameterValue(0, &value, sizeof(value));
    node->ActivateOutput(0);
    return CKBR_OK;
}

CKERROR CreateProbeProto(CKBehaviorPrototype **out) {
    auto *proto = CreateCKBehaviorPrototype("SDK probe");
    proto->DeclareInput("In");
    proto->DeclareOutput("Out");
    proto->DeclareInParameter("Number", CKPGUID_INT);
    proto->DeclareOutParameter("Twice", CKPGUID_INT);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(ProbeFunction);
    *out = proto;
    return CK_OK;
}

// One real CK prototype allows both frame scheduling and coalesced input to be
// observed without a clock. "Stream" yields 25%, 50%, 100%. "Sample" alone
// finishes immediately. The mask and count expose exactly which step ran.
const CKGUID StreamId(0x6430ab92, 0x4c7809be);
int streamExecutions;

int ExecuteStream(const CKBehaviorContext &call) {
    auto *node = call.Behavior;
    ++streamExecutions;
    int mask = 0;
    for (int i = 0; i < 2; ++i) {
        if (node->IsInputActive(i)) {
            mask |= 1 << i;
            node->ActivateInput(i, FALSE);
        }
    }
    int amount = 0, step = 0;
    if (node->GetInputParameterValue(0, &amount) != CK_OK || amount < 0)
        return CKBR_PARAMETERERROR;
    if (!amount)
        return CKBR_OK;
    if (!mask && node->GetLocalParameterValue(0, &step) != CK_OK)
        return CKBR_PARAMETERERROR;
    if (mask == 2)
        step = 2;
    if (step < 0 || step > 2)
        return CKBR_PARAMETERERROR;
    const int progress = amount / (4 >> step);
    node->SetOutputParameterValue(0, &progress, sizeof progress);
    node->SetOutputParameterValue(1, &mask, sizeof mask);
    node->ActivateOutput(step);
    ++step;
    // Change an internal data source, not an ordinary caller-supplied literal.
    auto *bound = node->GetInputParameter(1);
    auto *local = node->GetLocalParameter(0);
    if (bound->GetDirectSource() != local && bound->SetDirectSource(local) != CK_OK)
        return CKBR_PARAMETERERROR;
    node->SetLocalParameterValue(0, &step, sizeof step);
    return step < 3 ? CKBR_ACTIVATENEXTFRAME : CKBR_OK;
}

CKERROR CreateStreamProto(CKBehaviorPrototype **out) {
    auto *p = CreateCKBehaviorPrototype("Stream probe");
    p->DeclareInput("Stream");
    p->DeclareInput("Sample");
    p->DeclareOutput("First");
    p->DeclareOutput("Middle");
    p->DeclareOutput("Last");
    p->DeclareInParameter("Amount", CKPGUID_INT);
    p->DeclareInParameter("Current Step", CKPGUID_INT);
    p->DeclareOutParameter("Progress", CKPGUID_INT);
    p->DeclareOutParameter("Inputs", CKPGUID_INT);
    p->DeclareLocalParameter("Step", CKPGUID_INT);
    p->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    p->SetFunction(ExecuteStream);
    *out = p;
    return CK_OK;
}

const CKGUID UnsupportedOutputId(0x6430ab92, 0x4c7809bd);

CKERROR CreateUnsupportedOutputProto(CKBehaviorPrototype **out) {
    auto *proto = CreateCKBehaviorPrototype("Unsupported output probe");
    proto->DeclareInput("In");
    proto->DeclareOutput("Out");
    proto->DeclareOutParameter("Pointer", CKPGUID_POINTER);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction([](const CKBehaviorContext &) {
        ++probeExecutions;
        return int(CKBR_OK);
    });
    *out = proto;
    return CK_OK;
}

const CKGUID SnapshotId(0x6430ab92, 0x4c7809bc);
int snapshotRuns;

int SnapshotFunction(const CKBehaviorContext &call) {
    auto *node = call.Behavior;
    ++snapshotRuns;
    node->ActivateInput(0, FALSE);
    auto *owner = node->GetOwner();
    auto *target = node->GetTarget();
    CK_ID a = owner ? owner->GetID() : 0, b = target ? target->GetID() : 0;
    node->SetOutputParameterValue(0, &a, sizeof a);
    node->SetOutputParameterValue(1, &b, sizeof b);
    int n = 0;
    if (node->GetInputParameterValue(0, &n) != CK_OK)
        return CKBR_PARAMETERERROR;
    if (n == 2 && node->GetInputParameterObject(1) != target)
        return CKBR_PARAMETERERROR;
    if (n == 3)
        node->SetLocalParameterValue(2, &target, sizeof target);
    if (n == 4) {
        auto *bound = node->GetLocalParameter(3);
        if (!bound || bound->SetValue(&b, sizeof b) != CK_OK ||
            node->GetTargetParameter()->SetDirectSource(bound) != CK_OK)
            return CKBR_PARAMETERERROR;
    }
    node->SetOutputParameterValue(2, &n, sizeof n);
    if (n) {
        node->ActivateOutput(0);
        node->ActivateOutput(1);
    }
    return CKBR_OK;
}

CKERROR CreateSnapshotProto(CKBehaviorPrototype **out) {
    auto *p = CreateCKBehaviorPrototype("Snapshot probe");
    p->DeclareInput("Go");
    p->DeclareOutput("Done");
    p->DeclareOutput("Done");
    p->DeclareInParameter("Mode", CKPGUID_INT);
    p->DeclareInParameter("Reference", CKPGUID_3DENTITY);
    p->DeclareOutParameter("Who", CKPGUID_3DENTITY);
    p->DeclareOutParameter("Who", CKPGUID_3DENTITY);
    p->DeclareOutParameter("Mode", CKPGUID_INT);
    p->DeclareSetting("Switch", CKPGUID_BOOL);
    p->DeclareLocalParameter("Count", CKPGUID_INT);
    p->DeclareLocalParameter("Native Cache", CKPGUID_POINTER);
    p->DeclareLocalParameter("Bound Target", CKPGUID_3DENTITY);
    p->SetApplyToClassID(CKCID_3DENTITY);
    p->SetBehaviorFlags(CKBEHAVIOR_TARGETABLE);
    p->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    p->SetFunction(SnapshotFunction);
    *out = p;
    return CK_OK;
}

CKERROR CreatePhysicsImpulseProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("SetPhysicsImpulse");
    proto->DeclareInput("In");
    proto->DeclareOutput("Out");
    proto->DeclareInParameter("Position", CKPGUID_VECTOR);
    proto->DeclareInParameter("PosRef", CKPGUID_3DENTITY);
    proto->DeclareInParameter("Direction", CKPGUID_VECTOR);
    proto->DeclareInParameter("DirRef", CKPGUID_3DENTITY);
    proto->DeclareInParameter("Impulse", CKPGUID_FLOAT);
    proto->DeclareSetting("Direction as point", CKPGUID_BOOL);
    proto->DeclareSetting("Constant force", CKPGUID_BOOL);
    proto->SetApplyToClassID(CKCID_3DENTITY);
    proto->SetBehaviorFlags(CKBEHAVIOR_TARGETABLE);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(NoOpBehaviorFn);
    *pproto = proto;
    return CK_OK;
}

CKERROR CreateKeyEventProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("Key Event");
    proto->DeclareInput("On");
    proto->DeclareInput("Off");
    proto->DeclareOutput("Pressed");
    proto->DeclareOutput("Released");
    proto->DeclareInParameter("Key", CKPGUID_KEY);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(NoOpBehaviorFn);
    *pproto = proto;
    return CK_OK;
}

CKERROR CreatePhysicsForceProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("SetPhysicsForce");
    proto->DeclareInput("On");
    proto->DeclareInput("Off");
    proto->DeclareOutput("Out 0");
    proto->DeclareOutput("Out 1");
    proto->DeclareInParameter("Position", CKPGUID_VECTOR);
    proto->DeclareInParameter("PosRef", CKPGUID_3DENTITY);
    proto->DeclareInParameter("Direction", CKPGUID_VECTOR);
    proto->DeclareInParameter("DirRef", CKPGUID_3DENTITY);
    proto->DeclareInParameter("Force", CKPGUID_FLOAT);
    proto->SetApplyToClassID(CKCID_3DENTITY);
    proto->SetBehaviorFlags(CKBEHAVIOR_TARGETABLE);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(NoOpBehaviorFn);
    *pproto = proto;
    return CK_OK;
}

CKERROR CreateObjectLoadProto(CKBehaviorPrototype **pproto) {
    auto *proto = CreateCKBehaviorPrototype("Object Load");
    proto->DeclareInput("In");
    proto->DeclareOutput("Out");
    proto->DeclareInParameter("File", CKPGUID_STRING);
    proto->DeclareInParameter("Master", CKPGUID_STRING);
    proto->DeclareInParameter("Class", CKPGUID_CLASSID);
    proto->DeclareInParameter("AddToScene", CKPGUID_BOOL);
    proto->DeclareInParameter("ReuseMeshes", CKPGUID_BOOL);
    proto->DeclareInParameter("ReuseMaterials", CKPGUID_BOOL);
    proto->DeclareSetting("Dynamic", CKPGUID_BOOL);
    proto->DeclareOutParameter("Objects", CKPGUID_OBJECTARRAY);
    proto->DeclareOutParameter("MasterObj", CKPGUID_OBJECT);
    proto->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    proto->SetFunction(StubObjectLoadFn);
    *pproto = proto;
    return CK_OK;
}

// Reject only the final edit notification on a physically attached node.
// The test can also simulate an external writer taking over the first graph.
const CKGUID RejectId(0x6430ab92, 0x4c7809c1);
CKBehaviorLink *rejectedEdge{};
CKBehaviorIO *externalTarget{};
CKERROR CreateRejectProto(CKBehaviorPrototype **out) {
    auto *p = CreateCKBehaviorPrototype("Reject edit probe");
    p->DeclareInput("In");
    p->DeclareOutput("Out");
    p->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    p->SetFunction(ProbeFunction);
    p->SetBehaviorCallbackFct([](const CKBehaviorContext &call) -> CKERROR {
        if (call.CallbackMessage != CKM_BEHAVIOREDITED || !call.Behavior->GetParent())
            return CK_OK;
        if (rejectedEdge)
            rejectedEdge->SetOutBehaviorIO(externalTarget);
        return CKBR_GENERICERROR;
    });
    *out = p;
    return CK_OK;
}

// Only class identity and parameter types are needed for the graph test.
// The headless host does not construct the renderer or draw a glyph.
template <CK_CLASSID Cid> class HeadlessRenderAsset final : public CKBeObject {
public:
    explicit HeadlessRenderAsset(CKContext *ck) : CKBeObject(ck) {}

    CK_CLASSID GetClassID() override { return Cid; }

    static CKObject *Create(CKContext *ck) { return new HeadlessRenderAsset(ck); }
};

CKERROR CreateTextProbe(CKBehaviorPrototype **out) {
    auto *p = CreateCKBehaviorPrototype("2D Text");
    p->DeclareInput("In");
    p->DeclareOutput("Out");
    p->DeclareSetting("Flags", CKPGUID_TEXTPROPERTIES);
    p->DeclareInParameter("Font", CKPGUID_FONT);
    p->DeclareInParameter("Text", CKPGUID_STRING);
    p->DeclareInParameter("Align", CKPGUID_ALIGNMENT);
    p->DeclareInParameter("Margin", CKPGUID_RECT);
    p->DeclareInParameter("Offset", CKPGUID_2DVECTOR);
    p->DeclareInParameter("Indent", CKPGUID_2DVECTOR);
    p->DeclareInParameter("Background", CKPGUID_MATERIAL);
    p->DeclareInParameter("Size", CKPGUID_PERCENTAGE);
    p->DeclareInParameter("Caret", CKPGUID_MATERIAL);
    p->SetApplyToClassID(CKCID_2DENTITY);
    p->SetBehaviorFlags(CKBEHAVIOR_TARGETABLE);
    p->SetFlags(CK_BEHAVIORPROTOTYPE_NORMAL);
    p->SetFunction([](const CKBehaviorContext &call) {
        call.Behavior->ActivateInput(0, FALSE);
        call.Behavior->ActivateOutput(0);
        return int(CKBR_OK);
    });
    *out = p;
    return CK_OK;
}

void RegisterHeadlessPrototypes(XObjectDeclarationArray *reg) {
    auto addDecl = [&](const char *name, CKGUID guid, CKDLL_CREATEPROTOFUNCTION fn,
                       CK_CLASSID cid = CKCID_BEOBJECT) {
        auto *decl = CreateCKObjectDeclaration(const_cast<char *>(name));
        decl->SetType(CKDLL_BEHAVIORPROTOTYPE);
        decl->SetGuid(guid);
        decl->SetVersion(0x00010000);
        decl->SetCreationFunction(fn);
        decl->SetCompatibleClassId(cid);
        CKStoreDeclaration(reg, decl);
    };
    addDecl("2D Text", VT_INTERFACE_2DTEXT, CreateTextProbe, CKCID_2DENTITY);
    addDecl("SDK probe", ProbeId, CreateProbeProto);
    addDecl("Reject edit probe", RejectId, CreateRejectProto);
    addDecl("Stream probe", StreamId, CreateStreamProto);
    addDecl("Unsupported output probe", UnsupportedOutputId, CreateUnsupportedOutputProto);
    addDecl("Snapshot probe", SnapshotId, CreateSnapshotProto, CKCID_3DENTITY);
    addDecl("Keep Active", VT_LOGICS_KEEPACTIVE, CreateKeepActiveProto);
    addDecl("Per Second", VT_LOGICS_PERSECOND, CreatePerSecondProto);
    addDecl("SetPhysicsImpulse", PHYSICS_RT_PHYSICSIMPULSE, CreatePhysicsImpulseProto,
            CKCID_3DENTITY);
    addDecl("Key Event", VT_CONTROLLERS_KEYEVENT, CreateKeyEventProto);
    addDecl("SetPhysicsForce", PHYSICS_RT_PHYSICSFORCE, CreatePhysicsForceProto, CKCID_3DENTITY);
    addDecl("Object Load", VT_NARRATIVES_OBJECTLOAD, CreateObjectLoadProto);
    BML::GraphRuntime::Register(reg);
}

#ifdef _WIN32
extern "C" __declspec(dllimport) void BMLTestSetPrototypeDeclarations(CKDLL_OBJECTDECLARATIONFUNCTION);
#else
extern "C" void BMLTestSetPrototypeDeclarations(CKDLL_OBJECTDECLARATIONFUNCTION);
#endif

class HeadlessCkEnvironment final : public ::testing::Environment {
public:
    void SetUp() override {
        ASSERT_EQ(CK_OK, CKStartUp());
        BML::Test::RegisterStub3dClasses();
        CKClassRegister(CKCID_MESH, CKCID_BEOBJECT, nullptr, HeadlessRenderAsset<CKCID_MESH>::Create,
            +[]() -> CKSTRING { return const_cast<char *>("Mesh"); }, nullptr, nullptr);
        CKClassRegisterAssociatedParameter(CKCID_MESH, CKPGUID_MESH);
        CKClassRegister(
            CKCID_2DENTITY, CKCID_RENDEROBJECT, nullptr,
            HeadlessRenderAsset<CKCID_2DENTITY>::Create,
            +[]() -> CKSTRING { return const_cast<CKSTRING>("2D Entity"); }, nullptr, nullptr);
        CKClassRegister(
            CKCID_MATERIAL, CKCID_BEOBJECT, nullptr, HeadlessRenderAsset<CKCID_MATERIAL>::Create,
            +[]() -> CKSTRING { return const_cast<CKSTRING>("Material"); }, nullptr, nullptr);
        CKClassRegisterAssociatedParameter(CKCID_2DENTITY, CKPGUID_2DENTITY);
        CKClassRegisterAssociatedParameter(CKCID_MATERIAL, CKPGUID_MATERIAL);
        CKBuildClassHierarchyTable();
        BMLTestSetPrototypeDeclarations(RegisterHeadlessPrototypes);

        auto *plugins = CKGetPluginManager();
        ASSERT_NE(plugins, nullptr);
        ASSERT_EQ(CK_OK, plugins->RegisterPlugin(const_cast<char *>(BML_TEST_PROTOTYPE_FIXTURE)));
        ASSERT_NE(CKGetObjectDeclarationFromGuid(ProbeId), nullptr);
    }
    void TearDown() override { CKShutdown(); }
};
const auto *environment = ::testing::AddGlobalTestEnvironment(new HeadlessCkEnvironment);

class DeletionObserver final : public CKBaseManager {
public:
    explicit DeletionObserver(CKContext *ck)
        : CKBaseManager(ck, CKGUID(0x7b18f1b4, 0x2aac78d3), (CKSTRING)"Deletion observer") {
        ck->RegisterNewManager(this);
    }
    CKDWORD GetValidFunctionsMask() override { return CKMANAGER_FUNC_OnSequenceToBeDeleted; }
    CKERROR SequenceToBeDeleted(CK_ID *ids, int count) override {
        if (auto *host = BML_GetModContext()) {
            BML::GraphRuntime::Deleted(ids, count);
            host->ObjectRefs().Invalidate(ids, count);
        }
        return CK_OK;
    }
};

class BehaviorHost {
    CKContext *ck{};
    uint64_t sequence{};
    std::unique_ptr<ModContext> loader;
public:
    struct ActiveMod { uint64_t Context{}; };
    void SetUp() {
        ASSERT_EQ(CK_OK, CKCreateContext(&ck, nullptr, 0,
                                         CK_CONFIG_DISABLEDINPUT | CK_CONFIG_DISABLEDSOUND));
        // Register CKPGUID_KEY & CKPGUID_3DENTITY if omitted by headless CK2.
        if (CKParameterManager *pm = ck->GetParameterManager()) {
            auto registerType = [&](CKGUID guid, const char *name, CK_CLASSID cid = 0) {
                if (auto *existing = pm->GetParameterTypeDescription(guid)) {
                    if (cid)
                        existing->Cid = cid;
                    return;
                }
                auto base = cid ? CKPGUID_BEOBJECT : CKPGUID_INT;
                CKParameterTypeDesc type = *pm->GetParameterTypeDescription(base);
                type.Guid = guid;
                type.DerivedFrom = base;
                type.Cid = cid;
                type.TypeName = const_cast<char *>(name);
                pm->RegisterParameterType(&type);
            };
            registerType(CKPGUID_2DENTITY, "2D Entity", CKCID_2DENTITY);
            registerType(CKPGUID_MESH, "Mesh", CKCID_MESH);
            CKGetClassDesc(CKCID_MESH)->Parameter = CKPGUID_MESH;
            registerType(CKPGUID_MATERIAL, "Material", CKCID_MATERIAL);
            CKGetClassDesc(CKCID_2DENTITY)->Parameter = CKPGUID_2DENTITY;
            CKGetClassDesc(CKCID_MATERIAL)->Parameter = CKPGUID_MATERIAL;
            registerType(CKGUID(0x7c45ad01, 0x1472568b), "Test scalar");
            registerType(CKPGUID_TEXTPROPERTIES, "Text Flags");
            registerType(CKPGUID_FONT, "Font");
            registerType(CKPGUID_ALIGNMENT, "Alignment");
            if (!pm->GetParameterTypeDescription(CKPGUID_KEY)) {
                const CKParameterTypeDesc *intDesc = pm->GetParameterTypeDescription(CKPGUID_INT);
                ASSERT_NE(intDesc, nullptr);
                CKParameterTypeDesc keyDesc = *intDesc;
                keyDesc.Guid = CKPGUID_KEY;
                keyDesc.DerivedFrom = CKPGUID_INT;
                keyDesc.TypeName = const_cast<char *>("Key");
                pm->RegisterParameterType(&keyDesc);
            }
            if (CKParameterTypeDesc *existing3d =
                    pm->GetParameterTypeDescription(CKPGUID_3DENTITY)) {
                existing3d->Cid = CKCID_3DENTITY;
            } else {
                const CKParameterTypeDesc *objDesc =
                    pm->GetParameterTypeDescription(CKPGUID_BEOBJECT);
                ASSERT_NE(objDesc, nullptr);
                CKParameterTypeDesc eDesc = *objDesc;
                eDesc.Guid = CKPGUID_3DENTITY;
                eDesc.DerivedFrom = CKPGUID_BEOBJECT;
                eDesc.Cid = CKCID_3DENTITY;
                eDesc.TypeName = const_cast<char *>("3D Entity");
                pm->RegisterParameterType(&eDesc);
            }
            if (CKClassDesc *cd = CKGetClassDesc(CKCID_3DENTITY))
                cd->Parameter = CKPGUID_3DENTITY;
        }

        // Create a live Level & Scene so BallSticky's OnLoad can add Ball_Sticky_Ref to current scene.
        auto *level = CKLevel::Cast(ck->CreateObject(CKCID_LEVEL, const_cast<char *>("Level")));
        auto *scene = CKScene::Cast(ck->CreateObject(CKCID_SCENE, const_cast<char *>("Scene")));
        ASSERT_NE(level, nullptr);
        ASSERT_NE(scene, nullptr);
        ck->SetCurrentLevel(level);
        level->AddScene(scene);
        ASSERT_EQ(level->LaunchScene(scene), CK_OK);

        loader = std::make_unique<ModContext>(ck);
        currentHost = loader.get();
        new DeletionObserver(ck);
    }
    CKContext *CK() { return ck; }
    ModContext &Host() { return *loader; }
    ActiveMod LoadBuiltinMod(const char *) {
        loader->owners.insert(++sequence);
        return {sequence};
    }
    void UnloadMod(ActiveMod &mod) {
        if (mod.Context) {
            EXPECT_EQ(BML::GraphRuntime::Retire(mod.Context), BML_OK);
            loader->owners.erase(mod.Context);
            mod.Context = 0;
        }
    }
    ~BehaviorHost() {
        if (loader) {
            loader->ResetVirtoolsWorld();
            currentHost = nullptr;
            loader.reset();
        }
        if (ck)
            CKCloseContext(ck);
    }
};

#include "CallTests.inl"
#include "RunTests.inl"
#include "GraphTests.inl"
#include "EditTests.inl"
#include "ReplacementTests.inl"
#include "SceneTests.inl"
} // namespace
