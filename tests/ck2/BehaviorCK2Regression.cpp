#include <cstdio>
#include <cstring>
#include <string>
#include <stdexcept>
#include <string_view>

#include "CKAll.h"
#include "Loader/ModContext.h"

extern "C" int BML_CDECL BML_GetInterface(const char *id, uint16_t major, const void **out) {
    *out = nullptr;
    if (std::strcmp(id, BML_BEHAVIOR_INTERFACE_ID))
        return BML_ERROR_NOT_FOUND;
    if (major != BML_BEHAVIOR_INTERFACE_MAJOR)
        return BML_ERROR_VERSION_MISMATCH;
    *out = &BML::BehaviorRuntime::Calls();
    return BML_OK;
}

namespace {

const CKGUID kPrototype(0x70102341, 0x31004177);
bool g_SwapPins = false;
constexpr BML::Guid kBlock{0x70102341, 0x31004177};

void Require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}

template <class T> T Take(BML::Result<T> result, const char *name) {
    if (!result)
        throw std::runtime_error(std::string(name) + ": " + std::to_string(result.Code()));
    return result.Take();
}

int Read(CKParameter *parameter) {
    int value = 0;
    Require(parameter && parameter->GetValue(&value, FALSE) == CK_OK, "read int");
    return value;
}

void Write(CKParameter *parameter, int value) {
    Require(parameter && parameter->SetValue(&value, sizeof(value)) == CK_OK, "write int");
}

int Run(const CKBehaviorContext &) { return CKBR_OK; }

int Callback(const CKBehaviorContext &context) {
    if (context.CallbackMessage == CKM_BEHAVIORSETTINGSEDITED) {
        CKBOOL floating = FALSE;
        context.Behavior->GetLocalParameterValue(0, &floating);
        if (floating)
            context.Behavior->GetInputParameter(0)->SetGUID(CKPGUID_FLOAT, FALSE);
    }
    if (g_SwapPins && context.CallbackMessage == CKM_BEHAVIOREDITED) {
        g_SwapPins = false;
        auto *pin = context.Behavior->RemoveInputParameter(0);
        context.Behavior->AddInputParameter(pin);
    }
    return CK_OK;
}

CKERROR Prototype(CKBehaviorPrototype **out) {
    *out = CreateCKBehaviorPrototype("Behavior regression fixture");
    (*out)->DeclareInput("In");
    (*out)->DeclareInParameter("Value", CKPGUID_INT, "7");
    (*out)->DeclareInParameter("Other", CKPGUID_INT, "9");
    (*out)->DeclareSetting("Floating", CKPGUID_BOOL, "FALSE");
    (*out)->SetBehaviorFlags(static_cast<CK_BEHAVIOR_FLAGS>(
        CKBEHAVIOR_VARIABLEPARAMETERINPUTS | CKBEHAVIOR_VARIABLEINPUTS));
    (*out)->SetFunction(Run);
    (*out)->SetBehaviorCallbackFct(Callback, CKCB_BEHAVIORSETTINGSEDITED | CKCB_BEHAVIOREDITED);
    return CK_OK;
}

void Register(XObjectDeclarationArray *registry) {
    auto *declaration = CreateCKObjectDeclaration("Behavior regression fixture");
    declaration->SetGuid(kPrototype);
    declaration->SetType(CKDLL_BEHAVIORPROTOTYPE);
    declaration->SetCompatibleClassId(CKCID_BEOBJECT);
    declaration->SetCreationFunction(Prototype);
    CKStoreDeclaration(registry, declaration);
}

int Count() { return 1; }

CKPluginInfo *Info(int) {
    static CKPluginInfo info{};
    info.m_Type = CKPLUGIN_BEHAVIOR_DLL;
    info.m_GUID = CKGUID(0x70102341, 0x31004178);
    info.m_Summary = "Behavior regression fixture";
    info.m_Description = "Behavior regression fixture";
    return &info;
}

struct Fixture {
    ModContext host;
    BML::BehaviorService service;
    CKBehavior *Graph;

    explicit Fixture(CKContext *context)
        : host(context), service(BML::Context(uint64_t{1}).Behavior()),
          Graph(CKBehavior::Cast(context->CreateObject(CKCID_BEHAVIOR, "Test graph"))) {
        Require(Graph != nullptr, "create graph");
        Graph->UseGraph();
        currentHost = &host;
        host.owners.insert(1);
    }

    ~Fixture() {
        host.ResetVirtoolsWorld();
        currentHost = nullptr;
    }

    BML::GraphSnapshot Inspect() {
        return Take(service.Inspect(host.ObjectRefs().Issue(Graph)), "inspect");
    }

    BML::Patch Add(const BML::Block &block) {
        auto edit = Inspect().Edit();
        edit.Add(block);
        return Take(service.Commit(edit), "add");
    }
};

void Values(Fixture &fixture, bool conflict, bool overlap) {
    auto *source = fixture.Graph->CreateOutputParameter("Source", CKPGUID_INT);
    auto *relay = fixture.Graph->CreateOutputParameter("Relay", CKPGUID_INT);
    auto *destination = fixture.Graph->CreateLocalParameter("Destination", CKPGUID_INT);
    Write(source, 10);
    Write(relay, 30);
    Write(destination, 99);
    Require(source->AddDestination(relay) == CK_OK, "source destination");
    Require(relay->AddDestination(destination) == CK_OK, "relay destination");
    Require(source->AddDestination(destination) == CK_OK, "diamond destination");
    Write(source, 10);
    Require(Read(relay) == 10 && Read(destination) == 10, "native diamond propagation");
    Write(relay, 30);
    Write(destination, 99);
    auto graph = fixture.Inspect();
    auto edit = graph.Edit();
    // A patch edits only the specified storage. CK propagation is kept for
    // normal execution and must not leak into the transaction or its undo.
    edit.Set(graph.Local(0), overlap ? 40 : 20);
    if (!overlap)
        edit.Set(graph.Pout(1), 20);
    edit.Set(graph.Pout(0), 20);
    auto patch = Take(fixture.service.Commit(edit), "apply values");
    Require(Read(source) == 20 && Read(relay) == (overlap ? 30 : 20) &&
            Read(destination) == (overlap ? 40 : 20), "patch propagated through the diamond");
    auto *later = fixture.Graph->CreateLocalParameter("Later destination", CKPGUID_INT);
    Write(later, 123);
    Require(source->AddDestination(later) == CK_OK, "late destination");
    if (conflict)
        Write(destination, 77);
    const auto closed = patch.Close();
    if (conflict) {
        Require(closed.Code() == BML_ERROR_ROLLBACK_CONFLICT, "changed destination must conflict");
        Require(Read(destination) == 77, "Close overwrote an external destination value");
    } else {
        Require(bool(closed), "close values");
        Require(Read(destination) == 99, "Close lost original destination value");
    }
    Require(Read(source) == 10 && Read(relay) == 30, "Close lost original Pout values");
    Require(Read(later) == 123, "Close propagated into a later destination");
    Require(source->GetDestinationCount() == 3 && source->GetDestination(0) == relay &&
            source->GetDestination(1) == destination && source->GetDestination(2) == later &&
            relay->GetDestinationCount() == 1 && relay->GetDestination(0) == destination,
            "Close changed destination relations or their order");
    if (conflict) {
        Write(destination, 20);
        Require(bool(patch.Close()), "retry");
        Require(Read(destination) == 99 && Read(source) == 10 && Read(relay) == 30,
                "retry did not restore the conflicted destination independently");
    }
}

void StaleSlot(Fixture &fixture, bool bind) {
    auto original = fixture.Add(BML::Block(kBlock).Pin(0, 7).Pin(1, 9));
    auto graph = fixture.Inspect();
    auto node = graph.Nodes().at(0);
    auto before = Take(node.Pin(0).Ref(), "before");
    Require(before.Get<int>().ValueOr(-1) == 7, "initial input");
    auto refresh = graph.Edit();
    refresh.Refresh(node);
    g_SwapPins = true;
    auto layout = Take(fixture.service.Commit(refresh), "refresh");
    Require(!before.IsValid() && !before.Set(55), "stale input reference");
    auto now = fixture.Inspect();
    auto input = now.Nodes().at(0).Pin(0);
    auto fresh = Take(input.Ref(), "fresh");
    Require(fresh.Get<int>().ValueOr(-1) == 9, "swapped input changed");
    auto change = now.Edit();
    change.Disconnect(input);
    if (bind)
        change.BindTo(change.AddLocal("Source", 55), input);
    else
        change.Set(input, 55);
    auto patch = Take(fixture.service.Commit(change), "change input");
    Require(!fresh.IsValid(), "input reference followed a replacement source");
    auto current = Take(fixture.Inspect().Nodes().at(0).Pin(0).Ref(), "changed source");
    Require(current.Get<int>().ValueOr(-1) == 55, "new pin source not installed");
    Require(bool(patch.Close()), "close input");
    Require(!current.IsValid(), "reference followed a restored source");
    auto restored = Take(fixture.Inspect().Nodes().at(0).Pin(0).Ref(), "restored input");
    Require(restored.Get<int>().ValueOr(-1) == 9, "input not restored");
    g_SwapPins = true;
    Require(bool(layout.Close()), "close layout");
    Require(!restored.IsValid() && !restored.Set(45), "reference survived EDITED reorder on close");
}

void ValueOnlyEdit(Fixture &fixture) {
    auto *source = fixture.Graph->CreateLocalParameter("Source", CKPGUID_INT);
    Write(source, 7);
    auto initial = fixture.Inspect();
    auto add = initial.Edit();
    auto node = add.Add(BML::Block(kBlock));
    add.BindTo(initial.Local(0), node.Pin(0));
    auto original = Take(fixture.service.Commit(add), "bind initial source");
    auto graph = fixture.Inspect();
    auto input = graph.Nodes().at(0).Pin(0);
    auto ref = Take(input.Ref(), "value input");
    auto edit = graph.Edit();
    edit.Set(graph.Local(0), 23);
    auto patch = Take(fixture.service.Commit(edit), "change value");
    Require(ref.Get<int>().ValueOr(-1) == 23, "value-only edit invalidated port");
    Require(bool(patch.Close()), "close value");
    Require(ref.Get<int>().ValueOr(-1) == 7, "value-only close invalidated port");
}

void PinType(Fixture &fixture, bool shared) {
    BML::Block block(kBlock);
    block.Setting(0, true).Refresh().Pin(0, 1.5f);
    auto detached = Take(fixture.service.Spawn(block), "spawn typed");
    Require(detached.Pin(0).Get<float>().ValueOr(-1) == 1.5f, "detached pin type");
    auto *source = fixture.Graph->CreateLocalParameter("Shared", CKPGUID_INT);
    Write(source, 7);
    auto patch = fixture.Add(block);
    auto *native = fixture.Graph->GetSubBehavior(0);
    auto *pin = native->GetInputParameter(0);
    Require(pin->GetGUID() == CKPGUID_FLOAT && pin->GetRealSource() &&
            pin->GetRealSource()->GetGUID() == CKPGUID_FLOAT, "graph pin source type");
    if (shared) {
        auto graph = fixture.Inspect();
        auto share = graph.Edit();
        auto first = graph.Nodes().at(0).Pin(1);
        auto second = share.Add(block);
        share.Disconnect(first);
        share.BindTo(graph.Local(0), first);
        share.BindTo(graph.Local(0), second.Pin(1));
        auto both = Take(fixture.service.Commit(share), "share source");
        auto data = Take(both.Resolve(second), "shared node");
        Require(source->GetGUID() == CKPGUID_INT && Read(source) == 7 &&
                native->GetInputParameter(1)->GetRealSource() == source &&
                data.Pin(1).Get<int>().ValueOr(-1) == 7, "shared source changed");
        Write(source, 12);
        Require(data.Pin(1).Get<int>().ValueOr(-1) == 12 &&
                Read(native->GetInputParameter(1)->GetRealSource()) == 12, "source not shared");
    }
}

void ForeignPinSource(Fixture &fixture) {
    auto *source = fixture.Graph->CreateLocalParameter("Foreign", CKPGUID_INT);
    Write(source, 42);
    auto graph = fixture.Inspect();
    auto edit = graph.Edit();
    auto node = edit.Add(BML::Block(kBlock).Setting(0, true).Refresh());
    edit.BindTo(graph.Local(0), node.Pin(0));
    Require(fixture.service.Commit(edit).Code() == BML_ERROR_TYPE_MISMATCH,
            "incompatible foreign source accepted");
    Require(source->GetGUID() == CKPGUID_INT && Read(source) == 42 &&
            fixture.Graph->GetSubBehaviorCount() == 0, "failed bind mutated foreign graph");
}

} // namespace

int main(int argc, char **argv) {
    try {
        Require(argc == 2, "pass a regression case name");
        Require(CKStartUp() == CK_OK, "startup");
        Require(CKGetPluginManager()->RegisterStaticPlugin(
            "BehaviorRegression", Count, Info, nullptr, Register) == CK_OK, "register plugin");
        CKContext *context = nullptr;
        Require(CKCreateContext(&context, nullptr, 0, 0) == CK_OK, "create context");
        {
            Fixture fixture(context);
            const std::string_view test(argv[1]);
            if (test == "values" || test == "value-conflict" || test == "value-overlap")
                Values(fixture, test == "value-conflict", test == "value-overlap");
            else if (test == "slot-set" || test == "slot-bind")
                StaleSlot(fixture, test == "slot-bind");
            else if (test == "slot-value-only")
                ValueOnlyEdit(fixture);
            else if (test == "pin-type" || test == "pin-type-shared")
                PinType(fixture, test == "pin-type-shared");
            else if (test == "pin-type-foreign")
                ForeignPinSource(fixture);
            else
                Require(false, "unknown regression case");
        }
        CKCloseContext(context);
        CKShutdown();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
