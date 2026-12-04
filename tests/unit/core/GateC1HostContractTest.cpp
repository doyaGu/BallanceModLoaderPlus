#include "GateC1ForeignHelper.h"
#include "GateC1StaticHelper.h"

#include "BML/BML.h"
#include "BML/Behavior.h"
#include "BML/Command.h"
#include "BML/DataShare.h"
#include "BML/DataShare.hpp"
#include "BML/Imc.h"
#include "BML/Interface.h"
#include "BML/Mod.hpp"
#include "BML/ModMenu.h"

#include "CKAll.h"

#include "Loader/ModContext.h"
#include "Loader/ModLoader.h"
#include "Loader/ModManager.h"
#include "Loader/ModRecord.h"
#include "Loader/NativeMod.h"
#include "Platform/Module.h"
#include "UI/Overlay.h"

#include <gtest/gtest.h>
#define ONIG_ESCAPE_REGEX_T_COLLISION
#include <oniguruma.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

std::atomic<std::uint64_t> g_TempCounter{1};

class CKEngineEnvironment final : public ::testing::Environment {
public:
    void SetUp() override {
        ASSERT_EQ(CK_OK, CKStartUp());
    }

    void TearDown() override {
        CKShutdown();
    }
};

const ::testing::Environment *const g_CkEnv =
    ::testing::AddGlobalTestEnvironment(new CKEngineEnvironment);

class TestModManager final : public ModManager {
public:
    explicit TestModManager(CKContext *ctx) : ModManager(ctx) {}

    ModContext *Context() const noexcept { return m_ModContext; }
    void SetRenderContextForTest(CKRenderContext *rc) noexcept { m_RenderContext = rc; }
    CKRenderContext *RenderContextForTest() const noexcept { return m_RenderContext; }
    bool StopRuntimeForTest() { return StopRuntime(); }
};

class HeadlessHostHarness {
public:
    void SetUp() {
        m_PreviousCwd = std::filesystem::current_path();
        const auto id = g_TempCounter.fetch_add(1, std::memory_order_relaxed);
        m_WorkDir = std::filesystem::temp_directory_path() /
            ("bml_gate_c1_host_" + std::to_string(id));
        std::filesystem::remove_all(m_WorkDir);
        std::filesystem::create_directories(m_WorkDir);
        std::filesystem::current_path(m_WorkDir);

        ASSERT_EQ(CK_OK, CKCreateContext(&m_CK, nullptr, 0, 0));
        ASSERT_NE(m_CK, nullptr);

        OnigEncoding encodings[3] = {
            ONIG_ENCODING_ASCII, ONIG_ENCODING_UTF8, ONIG_ENCODING_UTF16_LE};
        ASSERT_GE(onig_initialize(encodings, 3), 0);

        m_Manager = new TestModManager(m_CK);
        ASSERT_NE(m_Manager, nullptr);
        ASSERT_NE(m_Manager->Context(), nullptr);
        ASSERT_TRUE(m_Manager->Context()->PrepareHeadlessHostForTest());
        ASSERT_NE(Overlay::ImGuiCreateContext(), nullptr);
        {
            Overlay::ImGuiContextScope imguiScope;
            ASSERT_TRUE(m_Manager->Context()->StartRuntime());
        }
    }

    ~HeadlessHostHarness() {
        TearDown();
    }

    void TearDown() {
        if (m_TornDown)
            return;
        m_TornDown = true;
        if (m_Manager) {
            m_Manager->SetRenderContextForTest(nullptr);
            if (auto *ctx = m_Manager->Context()) {
                (void) ctx->Shutdown();
            }
        }
        if (m_CK) {
            CKCloseContext(m_CK);
            m_CK = nullptr;
            m_Manager = nullptr;
        }
        if (!m_PreviousCwd.empty()) {
            std::error_code ec;
            std::filesystem::current_path(m_PreviousCwd, ec);
        }
        if (!m_WorkDir.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(m_WorkDir, ec);
        }
    }

    TestModManager &Manager() { return *m_Manager; }
    ModContext &Host() { return *m_Manager->Context(); }
    ModLoader &Loader() { return m_Manager->Context()->GetModLoader(); }

    static std::shared_ptr<void> SelfModuleHandle() {
        const void *mod = BML::Platform::ModuleFromAddress(
            reinterpret_cast<const void *>(&SelfModuleHandle));
        return std::shared_ptr<void>(const_cast<void *>(mod), [](void *) {});
    }

    struct InstalledNative {
        ModRecord *Record = nullptr;
        NativeMod *Native = nullptr;
        BML_ModContextHandle Context = 0;
    };

    InstalledNative InstallNativeMod(const BML_ModInterfaceV2 *api) {
        std::string diag;
        auto native = NativeMod::Query(&Host(), api, diag);
        EXPECT_NE(native, nullptr) << diag;
        if (!native)
            return {};
        NativeMod *rawNative = native.get();
        ModRecord *record = &native->Registration();
        for (const auto &dep : native->Dependencies()) {
            EXPECT_EQ(BML_OK, Loader().RegisterDependencyForTest(record, dep));
        }
        EXPECT_TRUE(Loader().RegisterModForTest(record, SelfModuleHandle()));
        Loader().AttachNativeModForTest(record, std::move(native));
        BML_ModContextHandle ctx = Loader().IssueModContext(record);
        EXPECT_NE(ctx, 0u);
        EXPECT_EQ(BML_OK, rawNative->Create(ctx));
        EXPECT_EQ(BML_OK, rawNative->Load());
        Loader().AddActiveModForTest(record);
        return {record, rawNative, ctx};
    }

private:
    std::filesystem::path m_PreviousCwd;
    std::filesystem::path m_WorkDir;
    CKContext *m_CK = nullptr;
    TestModManager *m_Manager = nullptr;
    bool m_TornDown = false;
};

struct GateC1SampleProviderTable {
    BML_InterfaceHeader Header;
    int (*GetMagic)();
};

int ProviderMagic() {
    return 1337;
}

const char kSampleProviderIfaceId[] = "test.gate_c1.sample_provider";
const GateC1SampleProviderTable kSampleProviderTable = {
    BML_IFACE_HEADER(GateC1SampleProviderTable, kSampleProviderIfaceId, 1, 0),
    &ProviderMagic,
};

struct OwnedNativeState {
    std::atomic<int> UnloadCount{0};
    std::atomic<int> DestroyCount{0};
    BML_ModContextHandle Handle = 0;
};

int BML_CDECL GenericNativeCreate(BML_ModContextHandle ctx, void **out) {
    auto *state = new OwnedNativeState();
    state->Handle = ctx;
    *out = state;
    return BML_OK;
}

void BML_CDECL GenericNativeDestroy(void *instance) {
    auto *state = static_cast<OwnedNativeState *>(instance);
    if (state)
        state->DestroyCount.fetch_add(1, std::memory_order_relaxed);
    delete state;
}

void BML_CDECL LocalWatchNoop(const BML_DataShareEvent *, void *) {}

int BML_CDECL LocalCommandExecute(void *, const BML_CommandInvocation *) {
    return BML_COMMAND_STATUS_SUCCESS;
}

int BML_CDECL LocalMenuDraw(void *, BML_ModMenuPageFrame *) {
    return BML_OK;
}

BML_ModInterfaceV2 MakeSimpleNativeInterface(
    const BML_ModDefinition &def,
    const BML_ModCallbacksV2 &callbacks) {
    return BML_ModInterfaceV2{
        BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &def,
        &callbacks,
        &GenericNativeCreate,
        &GenericNativeDestroy,
    };
}

TEST(GateC1HostContractTest, GetModInterfaceForAndProviderUnloadDependents) {
    HeadlessHostHarness harness;
    harness.SetUp();

    static const BML_ModCallbacksV2 emptyCallbacks = BML_MOD_CALLBACKS_INIT;
    static const BML_ModDefinition providerDef{
        sizeof(BML_ModDefinition),
        "test.c1.provider",
        "Provider",
        "1.2.0",
        "Test",
        "Provider mod",
        "0.4.0",
        nullptr,
        0,
        sizeof(BML_ModDependency),
    };
    static const BML_ModInterfaceV2 providerApi =
        MakeSimpleNativeInterface(providerDef, emptyCallbacks);

    static const BML_ModDependency validDep{
        sizeof(BML_ModDependency), "test.c1.provider", "1.0.0", 0};
    static const BML_ModDefinition validConsumerDef{
        sizeof(BML_ModDefinition),
        "test.c1.consumer.ok",
        "ConsumerOK",
        "1.0.0",
        "Test",
        "Consumer mod",
        "0.4.0",
        &validDep,
        1,
        sizeof(BML_ModDependency),
    };
    static const BML_ModInterfaceV2 validConsumerApi =
        MakeSimpleNativeInterface(validConsumerDef, emptyCallbacks);

    static const BML_ModDependency tooHighDep{
        sizeof(BML_ModDependency), "test.c1.provider", "2.0.0", 0};
    static const BML_ModDefinition mismatchConsumerDef{
        sizeof(BML_ModDefinition),
        "test.c1.consumer.version_mismatch",
        "ConsumerBadVer",
        "1.0.0",
        "Test",
        "Consumer version mismatch",
        "0.4.0",
        &tooHighDep,
        1,
        sizeof(BML_ModDependency),
    };
    static const BML_ModInterfaceV2 mismatchConsumerApi =
        MakeSimpleNativeInterface(mismatchConsumerDef, emptyCallbacks);

    static const BML_ModDefinition unrelatedConsumerDef{
        sizeof(BML_ModDefinition),
        "test.c1.consumer.unrelated",
        "Unrelated",
        "1.0.0",
        "Test",
        "Unrelated mod",
        "0.4.0",
        nullptr,
        0,
        sizeof(BML_ModDependency),
    };
    static const BML_ModInterfaceV2 unrelatedConsumerApi =
        MakeSimpleNativeInterface(unrelatedConsumerDef, emptyCallbacks);

    auto provider = harness.InstallNativeMod(&providerApi);
    auto consumerOk = harness.InstallNativeMod(&validConsumerApi);
    auto consumerMismatch = harness.InstallNativeMod(&mismatchConsumerApi);
    auto unrelated = harness.InstallNativeMod(&unrelatedConsumerApi);

    ASSERT_EQ(BML_OK, BML_RegisterInterface(provider.Context, &kSampleProviderTable));

    // Built-in vs extension interface isolation.
    const void *found = nullptr;
    EXPECT_EQ(BML_ERROR_NOT_FOUND,
              BML_GetInterface(kSampleProviderIfaceId, 1, &found));
    EXPECT_EQ(found, nullptr);
    EXPECT_EQ(BML_ERROR_NOT_FOUND,
              BML_GetModInterfaceFor(provider.Context,
                                     BML_MOD_CONTEXT_INTERFACE_ID,
                                     BML_MOD_CONTEXT_INTERFACE_MAJOR,
                                     &found));

    static const BML_InterfaceHeader retiredIds[] = {
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.behavior", 1, 0),
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.command", 1, 0),
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.mod-menu", 1, 0),
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.speedrun", 1, 0),
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.ui", 1, 0),
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.mod", 1, 0),
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.mod.v2", 2, 0),
    };
    for (const auto &header : retiredIds) {
        SCOPED_TRACE(header.InterfaceId);
        found = &kSampleProviderTable;
        EXPECT_EQ(BML_ERROR_NOT_FOUND, BML_GetInterface(header.InterfaceId, 1, &found));
        EXPECT_EQ(found, nullptr);
        found = &kSampleProviderTable;
        EXPECT_EQ(BML_ERROR_NOT_FOUND, BML_GetInterface(header.InterfaceId, 2, &found));
        EXPECT_EQ(found, nullptr);
        EXPECT_EQ(BML_ERROR_ALREADY_EXISTS, BML_RegisterInterface(provider.Context, &header));
        EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
                  BML_UnregisterInterface(provider.Context, header.InterfaceId, header.MajorVersion));
        EXPECT_EQ(BML_ERROR_NOT_FOUND,
                  BML_GetModInterfaceFor(provider.Context, header.InterfaceId,
                                         header.MajorVersion, &found));
        EXPECT_EQ(found, nullptr);
    }

    static const BML_InterfaceHeader currentIds[] = {
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.behavior.v2", 2, 0),
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.command.v2", 2, 0),
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.mod-menu.v2", 2, 0),
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.speedrun.v2", 2, 0),
        BML_IFACE_HEADER(BML_InterfaceHeader, "bml.ui.v2", 2, 0),
    };
    for (const auto &header : currentIds) {
        SCOPED_TRACE(header.InterfaceId);
        ASSERT_EQ(BML_OK, BML_GetInterface(header.InterfaceId, 2, &found));
        ASSERT_NE(found, nullptr);
        EXPECT_STREQ(static_cast<const BML_InterfaceHeader *>(found)->InterfaceId,
                     header.InterfaceId);
        EXPECT_EQ(BML_ERROR_VERSION_MISMATCH, BML_GetInterface(header.InterfaceId, 1, &found));
        EXPECT_EQ(found, nullptr);
        EXPECT_EQ(BML_ERROR_ALREADY_EXISTS, BML_RegisterInterface(provider.Context, &header));
    }

    // Self-lookup succeeds.
    EXPECT_EQ(BML_OK,
              BML_GetModInterfaceFor(provider.Context, kSampleProviderIfaceId, 1, &found));
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(static_cast<const GateC1SampleProviderTable *>(found)->GetMagic(), 1337);

    // Valid declared dependent succeeds.
    found = nullptr;
    EXPECT_EQ(BML_OK,
              BML_GetModInterfaceFor(consumerOk.Context, kSampleProviderIfaceId, 1, &found));
    EXPECT_EQ(found, &kSampleProviderTable);

    // Unrelated consumer & insufficient SemVer consumer denied.
    found = nullptr;
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
              BML_GetModInterfaceFor(unrelated.Context, kSampleProviderIfaceId, 1, &found));
    EXPECT_EQ(found, nullptr);

    EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
              BML_GetModInterfaceFor(consumerMismatch.Context, kSampleProviderIfaceId, 1, &found));

    // SystemBml and invalid/expired handles denied/invalid.
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
              BML_GetModInterfaceFor(harness.Host().LoaderContextHandle(),
                                     kSampleProviderIfaceId, 1, &found));
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE,
              BML_GetModInterfaceFor(0, kSampleProviderIfaceId, 1, &found));
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE,
              BML_GetModInterfaceFor(999999u, kSampleProviderIfaceId, 1, &found));

    // Provider cannot unregister interface or unload while dependents live.
    EXPECT_EQ(BML_ERROR_BUSY,
              BML_UnregisterInterface(provider.Context, kSampleProviderIfaceId, 1));
    EXPECT_FALSE(harness.Loader().UnregisterModForTest(provider.Record));

    // Unload dependents, then provider succeeds.
    EXPECT_TRUE(harness.Loader().UnregisterModForTest(consumerOk.Record));
    EXPECT_TRUE(harness.Loader().UnregisterModForTest(consumerMismatch.Record));
    EXPECT_EQ(BML_OK,
              BML_UnregisterInterface(provider.Context, kSampleProviderIfaceId, 1));
    EXPECT_TRUE(harness.Loader().UnregisterModForTest(provider.Record));
}

TEST(GateC1HostContractTest, StaticAndSharedForwardingAndForeignAddressRejectionForNativeAndScript) {
    HeadlessHostHarness harness;
    harness.SetUp();

    static const BML_ModCallbacksV2 emptyCallbacks = BML_MOD_CALLBACKS_INIT;
    static const BML_ModDefinition nativeDef{
        sizeof(BML_ModDefinition),
        "test.c1.forward.native",
        "ForwardNative",
        "1.0.0",
        "Test",
        "Native forwarding",
        "0.4.0",
        nullptr,
        0,
        sizeof(BML_ModDependency),
    };
    static const BML_ModInterfaceV2 nativeApi =
        MakeSimpleNativeInterface(nativeDef, emptyCallbacks);
    auto nativeMod = harness.InstallNativeMod(&nativeApi);
    ASSERT_EQ(BML_OK, BML_RegisterInterface(nativeMod.Context, &kSampleProviderTable));

    // Register a synthetic Script owner record in ModLoader & ModResourceRegistry.
    struct SyntheticScriptMetadata {
        const char *GetID() const { return "test.c1.forward.script"; }
        const char *GetName() const { return "ForwardScript"; }
        const char *GetVersion() const { return "1.0.0"; }
        const char *GetAuthor() const { return "Test"; }
        const char *GetDescription() const { return "Script owner"; }
    } scriptMeta;
    ModRecord scriptRecord(&harness.Host());
    scriptRecord.Bind(scriptMeta);
    ASSERT_TRUE(harness.Loader().RegisterModForTest(&scriptRecord, nullptr));
    BML_ModContextHandle scriptCtx = 0;
    ASSERT_EQ(BML_OK,
              harness.Loader().Resources().IssueOwner(
                  scriptRecord.GetID(),
                  &scriptRecord,
                  nullptr,
                  harness.Loader().GetModGeneration(&scriptRecord),
                  BML::OwnerKind::Script,
                  scriptCtx));
    ASSERT_NE(scriptCtx, 0u);
    harness.Loader().AddActiveModForTest(&scriptRecord);

    BML_DataShare *share = BML_GetDataShare("gate_c1_forwarding");
    ASSERT_NE(share, nullptr);

    // 1. Static and shared forwarding with explicit ctx + owner-local callbacks succeed.
    const void *found = nullptr;
    EXPECT_EQ(BML_OK,
              GateC1Test::ForwardGetModInterfaceFromStatic(
                  nativeMod.Context, kSampleProviderIfaceId, 1, &found));
    EXPECT_EQ(found, &kSampleProviderTable);

    found = nullptr;
    EXPECT_EQ(BML_OK,
              GateC1Test::ForwardGetModInterfaceFromShared(
                  &BML_GetModInterfaceFor, nativeMod.Context, kSampleProviderIfaceId, 1, &found));
    EXPECT_EQ(found, &kSampleProviderTable);

    BML_DataShareWatchDesc localWatchDesc{};
    localWatchDesc.StructSize = sizeof(BML_DataShareWatchDesc);
    localWatchDesc.Key = "static_fwd";
    localWatchDesc.Mode = BML_DATASHARE_WATCH_CONTINUOUS;
    localWatchDesc.Execution = BML_DATASHARE_EXEC_GAME_THREAD;
    localWatchDesc.Callback = &LocalWatchNoop;

    BML_DataShareWatch wStatic = 0;
    EXPECT_EQ(BML_OK,
              GateC1Test::ForwardDataShareWatchFromStatic(
                  share, nativeMod.Context, &localWatchDesc, &wStatic, nullptr));
    EXPECT_NE(wStatic, 0u);
    EXPECT_EQ(BML_OK, BML_DataShare_CancelWatch(share, nativeMod.Context, wStatic));

    BML_DataShareWatch wShared = 0;
    EXPECT_EQ(BML_OK,
              GateC1Test::ForwardDataShareWatchFromShared(
                  &BML_DataShare_Watch, share, nativeMod.Context, &localWatchDesc, &wShared, nullptr));
    EXPECT_NE(wShared, 0u);
    EXPECT_EQ(BML_OK, BML_DataShare_CancelWatch(share, nativeMod.Context, wShared));

    BML_ImcClient imcStatic = nullptr;
    EXPECT_EQ(BML_OK,
              GateC1Test::ForwardImcOpenClientFromStatic(nativeMod.Context, &imcStatic));
    ASSERT_NE(imcStatic, nullptr);
    EXPECT_EQ(BML_OK, BML_Imc_CloseClient(imcStatic));

    BML_ImcClient imcShared = nullptr;
    EXPECT_EQ(BML_OK,
              GateC1Test::ForwardImcOpenClientFromShared(
                  &BML_Imc_OpenClient, nativeMod.Context, &imcShared));
    ASSERT_NE(imcShared, nullptr);
    EXPECT_EQ(BML_OK, BML_Imc_CloseClient(imcShared));

    // Also verify Script owner can open local DataShare watch + local command via self module.
    BML_DataShareWatch wScriptLocal = 0;
    EXPECT_EQ(BML_OK,
              BML_DataShare_Watch(share, scriptCtx, &localWatchDesc, &wScriptLocal, nullptr));
    EXPECT_NE(wScriptLocal, 0u);
    EXPECT_EQ(BML_OK, BML_DataShare_CancelWatch(share, scriptCtx, wScriptLocal));

    // 2. Foreign addresses in GateC1ForeignHelper rejected for BOTH Native and Script handles.
    const BML_CommandInterfaceV2 *cmdIface = nullptr;
    ASSERT_EQ(BML_OK,
              BML_GetInterface(BML_COMMAND_INTERFACE_ID, BML_COMMAND_INTERFACE_MAJOR,
                               reinterpret_cast<const void **>(&cmdIface)));
    ASSERT_NE(cmdIface, nullptr);

    const BML_ModMenuInterfaceV2 *menuIface = nullptr;
    ASSERT_EQ(BML_OK,
              BML_GetInterface(BML_MOD_MENU_INTERFACE_ID, BML_MOD_MENU_INTERFACE_MAJOR,
                               reinterpret_cast<const void **>(&menuIface)));
    ASSERT_NE(menuIface, nullptr);

    BML_DataShareWatchDesc foreignWatchDesc = localWatchDesc;
    foreignWatchDesc.Key = "foreign_watch";
    foreignWatchDesc.Callback = GateC1Test::ForeignDataShareWatchCallback();

    BML_CommandDefinition foreignCmd{};
    foreignCmd.StructSize = sizeof(BML_CommandDefinition);
    foreignCmd.Name = "foreign_cmd";
    foreignCmd.Execute = GateC1Test::ForeignCommandExecute();

    BML_ModMenuPage foreignPage{};
    foreignPage.StructSize = sizeof(BML_ModMenuPage);
    foreignPage.Id = "foreign.page";
    foreignPage.Label = "Foreign";
    foreignPage.Draw = GateC1Test::ForeignModMenuDraw();

    const void *foreignIface = GateC1Test::ForeignInterfaceHeader();

    for (BML_ModContextHandle handle : {nativeMod.Context, scriptCtx}) {
        // Foreign BML_InterfaceHeader struct
        EXPECT_NE(BML_OK, BML_RegisterInterface(handle, foreignIface));

        // Foreign command callback
        BML_CommandHandle cmdHandle = BML_COMMAND_INVALID_HANDLE;
        EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
                  cmdIface->Register(handle, &foreignCmd, &cmdHandle));
        EXPECT_EQ(cmdHandle, BML_COMMAND_INVALID_HANDLE);

        // Foreign ModMenu draw callback
        EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
                  menuIface->RegisterPage(handle, &foreignPage));

        // Foreign DataShare callback (both direct and via shared DLL forwarder)
        BML_DataShareWatch badWatch = 0;
        EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
                  BML_DataShare_Watch(share, handle, &foreignWatchDesc, &badWatch, nullptr));
        EXPECT_EQ(badWatch, 0u);
        EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
                  GateC1Test::ForwardDataShareWatchFromShared(
                      &BML_DataShare_Watch, share, handle, &foreignWatchDesc, &badWatch, nullptr));
    }

    // Confirm local callbacks succeed cleanly on native handle too.
    BML_CommandDefinition localCmd{};
    localCmd.StructSize = sizeof(BML_CommandDefinition);
    localCmd.Name = "gate_c1_local_cmd";
    localCmd.Execute = &LocalCommandExecute;
    BML_CommandHandle okCmd = BML_COMMAND_INVALID_HANDLE;
    EXPECT_EQ(BML_OK, cmdIface->Register(nativeMod.Context, &localCmd, &okCmd));
    EXPECT_NE(okCmd, BML_COMMAND_INVALID_HANDLE);
    EXPECT_EQ(BML_OK, cmdIface->Unregister(nativeMod.Context, okCmd));

    BML_ModMenuPage localPage{};
    localPage.StructSize = sizeof(BML_ModMenuPage);
    localPage.Id = "gate.c1.local.page";
    localPage.Label = "Local";
    localPage.Draw = &LocalMenuDraw;
    EXPECT_EQ(BML_OK, menuIface->RegisterPage(nativeMod.Context, &localPage));
    EXPECT_EQ(BML_OK, menuIface->UnregisterPage(nativeMod.Context, "gate.c1.local.page"));

    BML_DataShare_Release(share);
    EXPECT_TRUE(harness.Loader().UnregisterModForTest(&scriptRecord));
    EXPECT_TRUE(harness.Loader().UnregisterModForTest(nativeMod.Record));
}

TEST(GateC1HostContractTest, BehaviorOutputRecordsClearOnInvalidHandles) {
    HeadlessHostHarness harness;
    harness.SetUp();

    const BML_BehaviorInterfaceV2 *behavior = nullptr;
    ASSERT_EQ(BML_OK,
              BML_GetInterface(BML_BEHAVIOR_INTERFACE_ID, BML_BEHAVIOR_INTERFACE_MAJOR,
                               reinterpret_cast<const void **>(&behavior)));
    ASSERT_NE(behavior, nullptr);

    BML_BehaviorRunInfo info{sizeof(info)};
    info.State = 77;
    EXPECT_EQ(behavior->ReadRun(nullptr, &info, nullptr), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(info.StructSize, sizeof(info));
    EXPECT_EQ(info.State, 0u);

    BML_BehaviorBlock block{sizeof(block)};
    BML_BehaviorFramePolicy frames{sizeof(frames)};
    auto run = reinterpret_cast<BML_BehaviorRun>(1);
    EXPECT_EQ(behavior->Spawn(nullptr, {}, &block, &frames, &run, nullptr, nullptr),
              BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(run, nullptr);

    std::uint32_t framesCount = 77;
    std::uint32_t payloadSize = 99;
    EXPECT_EQ(behavior->TakeFrames(nullptr, nullptr, 0, 0, nullptr, 0,
                                   &framesCount, &payloadSize, nullptr),
              BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(framesCount, 0u);
    EXPECT_EQ(payloadSize, 0u);

    BML_BehaviorSession session = nullptr;
    ASSERT_EQ(behavior->OpenSession(harness.Host().LoaderContextHandle(), &session, nullptr),
              BML_OK);
    ASSERT_NE(session, nullptr);
    ASSERT_EQ(behavior->CloseSession(session), BML_OK);

    BML_ObjectRef reference{1, 2, 3};
    EXPECT_EQ(behavior->Reference(session, 1, &reference, nullptr),
              BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(reference.Domain, 0u);
    EXPECT_EQ(reference.Slot, 0u);
    EXPECT_EQ(reference.Generation, 0u);
}

TEST(GateC1HostContractTest, SystemBmlHandleRejectedAndRetiresCleanlyAcrossStopRuntime) {
    HeadlessHostHarness harness;
    harness.SetUp();

    const BML_ModContextHandle loaderCtx = harness.Host().LoaderContextHandle();
    ASSERT_NE(loaderCtx, 0u);

    BML_DataShare *share = BML_GetDataShare("gate_c1_system_bml");
    ASSERT_NE(share, nullptr);

    const void *found = nullptr;
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
              BML_GetModInterfaceFor(loaderCtx, kSampleProviderIfaceId, 1, &found));
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
              BML_RegisterInterface(loaderCtx, &kSampleProviderTable));

    BML_DataShareWatchDesc desc{};
    desc.StructSize = sizeof(BML_DataShareWatchDesc);
    desc.Key = "sys_watch";
    desc.Mode = BML_DATASHARE_WATCH_CONTINUOUS;
    desc.Execution = BML_DATASHARE_EXEC_GAME_THREAD;
    desc.Callback = &LocalWatchNoop;
    BML_DataShareWatch watch = 0;
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED,
              BML_DataShare_Watch(share, loaderCtx, &desc, &watch, nullptr));

    BML_ImcClient client = nullptr;
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED, BML_Imc_OpenClient(loaderCtx, &client));

    const BML_CommandInterfaceV2 *cmdIface = nullptr;
    ASSERT_EQ(BML_OK,
              BML_GetInterface(BML_COMMAND_INTERFACE_ID, BML_COMMAND_INTERFACE_MAJOR,
                               reinterpret_cast<const void **>(&cmdIface)));
    BML_CommandDefinition cmdDef{};
    cmdDef.StructSize = sizeof(BML_CommandDefinition);
    cmdDef.Name = "sys_bml_cmd";
    cmdDef.Execute = &LocalCommandExecute;
    BML_CommandHandle cmdHandle = BML_COMMAND_INVALID_HANDLE;
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED, cmdIface->Register(loaderCtx, &cmdDef, &cmdHandle));

    BML_DataShare_Release(share);

    // Holding an active OwnerLease on LoaderContextHandle blocks StopRuntime().
    BML::ModResourceRegistry::OwnerLease busyLease;
    ASSERT_EQ(BML_OK,
              harness.Loader().Resources().TryAcquireOwnerLease(loaderCtx, false, busyLease));
    EXPECT_FALSE(harness.Host().StopRuntime());
    EXPECT_NE(harness.Host().LoaderContextHandle(), 0u);

    // Releasing the lease allows retry to succeed and clear LoaderContextHandle.
    busyLease.Release();
    EXPECT_TRUE(harness.Host().StopRuntime());
    EXPECT_EQ(harness.Host().LoaderContextHandle(), 0u);
}

struct BlockingUnloadModState {
    BML_ModContextHandle Ctx = 0;
    BML_DataShare *Share = nullptr;
    BML_DataShareWatch Watch = 0;
    BML_CommandHandle Cmd = BML_COMMAND_INVALID_HANDLE;
    const BML_CommandInterfaceV2 *CmdIface = nullptr;
    const BML_ModContextInterface *ModCtxIface = nullptr;

    std::promise<void> EnteredCallback;
    std::shared_future<void> ReleaseCallback;
    std::atomic<bool> CallbackFinished{false};
    std::atomic<int> UnloadCount{0};
    std::atomic<int> ReleaseCount{0};
    std::atomic<int> DestroyCount{0};
    std::atomic<bool> CallbackWasActiveDuringUnload{false};
    int CmdUnregisterStatus = BML_ERROR_FAIL;
    int IfaceUnregisterStatus = BML_ERROR_FAIL;
    int LogStatus = BML_ERROR_FAIL;
    BML_ModHandle OwnerDuringUnload = 0;
};

static BlockingUnloadModState *g_ActiveBlockingState = nullptr;

void BML_CDECL BlockingCallerWatchCallback(const BML_DataShareEvent *, void *userData) {
    auto *state = static_cast<BlockingUnloadModState *>(userData);
    state->EnteredCallback.set_value();
    state->ReleaseCallback.wait();
    state->CallbackFinished.store(true, std::memory_order_release);
}

void BML_CDECL BlockingWatchRelease(void *userData) {
    auto *state = static_cast<BlockingUnloadModState *>(userData);
    state->ReleaseCount.fetch_add(1, std::memory_order_relaxed);
}

int BML_CDECL BlockingNativeCreate(BML_ModContextHandle ctx, void **out) {
    g_ActiveBlockingState->Ctx = ctx;
    *out = g_ActiveBlockingState;
    return BML_OK;
}

int BML_CDECL BlockingNativeUnload(void *instance, BML_ModContextHandle ctx) {
    auto *state = static_cast<BlockingUnloadModState *>(instance);
    state->UnloadCount.fetch_add(1, std::memory_order_relaxed);
    state->CallbackWasActiveDuringUnload.store(
        !state->CallbackFinished.load(std::memory_order_acquire),
        std::memory_order_relaxed);
    state->CmdUnregisterStatus = state->CmdIface->Unregister(ctx, state->Cmd);
    state->IfaceUnregisterStatus =
        BML_UnregisterInterface(ctx, kSampleProviderIfaceId, 1);
    constexpr char kUnloadMsg[] = "unloading cleanly";
    state->LogStatus =
        state->ModCtxIface->Log(ctx, BML_LOG_INFO, kUnloadMsg, sizeof(kUnloadMsg) - 1);
    (void) state->ModCtxIface->GetOwner(ctx, &state->OwnerDuringUnload);
    return BML_OK;
}

void BML_CDECL BlockingNativeDestroy(void *instance) {
    auto *state = static_cast<BlockingUnloadModState *>(instance);
    state->DestroyCount.fetch_add(1, std::memory_order_relaxed);
}

TEST(GateC1HostContractTest, ModManagerStopRuntimeRetainsContextWhileWorkerCallbackActiveAndOrdersUnloadReleaseDestroy) {
    HeadlessHostHarness harness;
    harness.SetUp();

    std::promise<void> releaseGate;
    BlockingUnloadModState state;
    state.ReleaseCallback = releaseGate.get_future().share();
    state.Share = BML_GetDataShare("gate_c1_blocking_unload");
    ASSERT_NE(state.Share, nullptr);
    ASSERT_EQ(BML_OK,
              BML_GetInterface(BML_COMMAND_INTERFACE_ID, BML_COMMAND_INTERFACE_MAJOR,
                               reinterpret_cast<const void **>(&state.CmdIface)));
    ASSERT_EQ(BML_OK,
              BML_GetInterface(BML_MOD_CONTEXT_INTERFACE_ID, BML_MOD_CONTEXT_INTERFACE_MAJOR,
                               reinterpret_cast<const void **>(&state.ModCtxIface)));
    g_ActiveBlockingState = &state;

    static const BML_ModDefinition modDef{
        sizeof(BML_ModDefinition),
        "test.c1.blocking.native",
        "BlockingNative",
        "1.0.0",
        "Test",
        "Blocking worker callback unload order",
        "0.4.0",
        nullptr,
        0,
        sizeof(BML_ModDependency),
    };
    static const BML_ModCallbacksV2 modCallbacks{
        sizeof(BML_ModCallbacksV2),
        nullptr,
        &BlockingNativeUnload,
        nullptr,
        nullptr,
    };
    static const BML_ModInterfaceV2 modApi{
        BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
        &modDef,
        &modCallbacks,
        &BlockingNativeCreate,
        &BlockingNativeDestroy,
    };

    auto installed = harness.InstallNativeMod(&modApi);
    ASSERT_NE(installed.Context, 0u);

    // Register interface, command, and CALLER_THREAD DataShare watch.
    ASSERT_EQ(BML_OK, BML_RegisterInterface(installed.Context, &kSampleProviderTable));
    BML_CommandDefinition cmdDef{};
    cmdDef.StructSize = sizeof(BML_CommandDefinition);
    cmdDef.Name = "blocking_mod_cmd";
    cmdDef.Execute = &LocalCommandExecute;
    ASSERT_EQ(BML_OK, state.CmdIface->Register(installed.Context, &cmdDef, &state.Cmd));

    BML_DataShareWatchDesc watchDesc{};
    watchDesc.StructSize = sizeof(BML_DataShareWatchDesc);
    watchDesc.Key = "blocking_key";
    watchDesc.Mode = BML_DATASHARE_WATCH_CONTINUOUS;
    watchDesc.Execution = BML_DATASHARE_EXEC_CALLER_THREAD;
    watchDesc.UserData = &state;
    watchDesc.Callback = &BlockingCallerWatchCallback;
    watchDesc.Release = &BlockingWatchRelease;
    ASSERT_EQ(BML_OK,
              BML_DataShare_Watch(state.Share, installed.Context, &watchDesc, &state.Watch, nullptr));

    // Simulate active render context on ModManager.
    harness.Manager().SetRenderContextForTest(reinterpret_cast<CKRenderContext *>(0x1));

    // Fire CALLER_THREAD watch on a worker thread and wait until callback is inside.
    auto enteredFuture = state.EnteredCallback.get_future();
    std::thread worker([&]() {
        const std::uint32_t payload = 42;
        EXPECT_EQ(1, BML_DataShare_Set(state.Share, "blocking_key", &payload, sizeof(payload)));
    });
    ASSERT_EQ(std::future_status::ready, enteredFuture.wait_for(std::chrono::seconds(5)));

    // 1. StopRuntime while worker callback is active: must retain m_RenderContext & defer OnUnload.
    EXPECT_FALSE(harness.Manager().StopRuntimeForTest());
    EXPECT_NE(harness.Manager().RenderContextForTest(), nullptr);
    EXPECT_EQ(state.UnloadCount.load(), 0);
    EXPECT_EQ(state.ReleaseCount.load(), 0);
    EXPECT_EQ(state.DestroyCount.load(), 0);

    // Owner handle is frozen: new work must be rejected cleanly with BML_ERROR_FROZEN.
    BML_ImcClient newClient = nullptr;
    EXPECT_EQ(BML_ERROR_FROZEN, BML_Imc_OpenClient(installed.Context, &newClient));

    // Unblock worker and join.
    releaseGate.set_value();
    worker.join();

    // 2. Retry StopRuntime: OnUnload runs after worker finished, Release & Destroy run once,
    //    teardown/log APIs succeed during OnUnload, and m_RenderContext is cleared.
    EXPECT_TRUE(harness.Manager().StopRuntimeForTest());
    EXPECT_EQ(harness.Manager().RenderContextForTest(), nullptr);
    EXPECT_EQ(state.UnloadCount.load(), 1);
    EXPECT_EQ(state.ReleaseCount.load(), 1);
    EXPECT_EQ(state.DestroyCount.load(), 1);
    EXPECT_FALSE(state.CallbackWasActiveDuringUnload.load());
    EXPECT_EQ(state.CmdUnregisterStatus, BML_OK);
    EXPECT_EQ(state.IfaceUnregisterStatus, BML_OK);
    EXPECT_EQ(state.LogStatus, BML_OK);
    EXPECT_NE(state.OwnerDuringUnload, 0u);

    BML_DataShare_Release(state.Share);
    g_ActiveBlockingState = nullptr;
}

struct CppWatchModCounters {
    std::atomic<int> LoadCount{0};
    std::atomic<int> UnloadCount{0};
    std::atomic<int> DestroyCount{0};
    std::atomic<int> WatchCallbacks{0};
};

static CppWatchModCounters *g_CppWatchCounters = nullptr;

class CppWatchContractMod final : public BML::Mod::Instance {
public:
    ~CppWatchContractMod() override {
        if (g_CppWatchCounters)
            g_CppWatchCounters->DestroyCount.fetch_add(1, std::memory_order_relaxed);
    }

    void OnLoad(const BML::Mod::Context &ctx) override {
        if (g_CppWatchCounters)
            g_CppWatchCounters->LoadCount.fetch_add(1, std::memory_order_relaxed);
        auto watched = ctx.DataShare("gate_c1_cpp_watch")
            .Watch(
                "value",
                [](const BML::DataShare::Event &) {
                    if (g_CppWatchCounters)
                        g_CppWatchCounters->WatchCallbacks.fetch_add(1, std::memory_order_relaxed);
                });
        EXPECT_TRUE(watched.HasValue());
        if (watched)
            m_Watch = std::move(watched.Value());
        EXPECT_TRUE(m_Watch.IsValid());
    }

    void OnUnload(const BML::Mod::Context &) override {
        if (g_CppWatchCounters)
            g_CppWatchCounters->UnloadCount.fetch_add(1, std::memory_order_relaxed);
    }

private:
    BML::DataShare::Handle m_Watch;
};

BML::Mod::Definition MakeCppWatchContractDef() {
    return BML::Mod::Definition{
        .Id = "test.c1.cpp.watch",
        .Name = "CppWatchContractMod",
        .Version = "1.0.0",
        .Author = "Test",
        .Description = "C++ BML_DEFINE_MOD single-pass unload test",
        .MinimumLoaderVersion = "0.4.0",
    };
}

TEST(GateC1HostContractTest, CppDefineModWithDataShareWatchUnloadsCleanlyInSingleStopRuntimePass) {
    HeadlessHostHarness harness;
    harness.SetUp();

    CppWatchModCounters counters;
    g_CppWatchCounters = &counters;

    const BML_ModInterfaceV2 *cppApi = nullptr;
    ASSERT_EQ(BML_OK,
              (::BML::Mod::Detail::GetInterface<CppWatchContractMod, &MakeCppWatchContractDef>(
                  BML_MOD_INTERFACE_MAJOR, &cppApi)));
    ASSERT_NE(cppApi, nullptr);

    auto installed = harness.InstallNativeMod(cppApi);
    ASSERT_NE(installed.Context, 0u);
    EXPECT_EQ(counters.LoadCount.load(), 1);

    // Trigger DataShare write + PumpAll() to confirm C++ watch actually fired before teardown.
    BML_DataShare *share = BML_GetDataShare("gate_c1_cpp_watch");
    ASSERT_NE(share, nullptr);
    const std::uint32_t v = 77;
    EXPECT_EQ(1, BML_DataShare_Set(share, "value", &v, sizeof(v)));
    BML::DataShareStore::PumpAll();
    EXPECT_EQ(counters.WatchCallbacks.load(), 1);
    BML_DataShare_Release(share);

    // Single StopRuntime() pass must cleanly cancel/pump/unload/destroy.
    EXPECT_TRUE(harness.Host().StopRuntime());
    EXPECT_EQ(counters.UnloadCount.load(), 1);
    EXPECT_EQ(counters.DestroyCount.load(), 1);
    EXPECT_EQ(harness.Loader().GetModCount(), 0);

    g_CppWatchCounters = nullptr;
}

} // namespace
