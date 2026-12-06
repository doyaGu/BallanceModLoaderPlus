#include "BML/BML.h"
#include "BML/Bui.h"
#include "BML/Bui.hpp"
#include "BML/Events.h"
#include "BML/HUD.hpp"
#include "BML/ImGui.h"
#include "BML/ImGui.hpp"
#include "BML/Mod.hpp"
#include "BML/ModMenu.h"
#include "BML/Scene.h"
#include "BML/Speedrun.h"
#include "BML/UI.h"

#include "CKAll.h"
#include "GateC1ForeignHelper.h"

#include "Api/EventApi.h"
#include "Loader/LoaderServices.h"
#include "Loader/ModContext.h"
#include "Loader/ModLoader.h"
#include "Loader/ModManager.h"
#include "Loader/ModRecord.h"
#include "Loader/NativeMod.h"
#include "ModMenu/ModMenu.h"
#include "ModMenu/ModMenuModel.h"
#include "Platform/Module.h"
#include "UI/Overlay.h"

#if BML_ENABLE_ANGELSCRIPT
#include "AngelScript/AngelScriptBindings.h"
#include "AngelScript/ScriptMod.h"
#include "Utils/StringUtils.h"
#endif

#include <gtest/gtest.h>
#define ONIG_ESCAPE_REGEX_T_COLLISION
#include <oniguruma.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

static_assert(!std::is_copy_constructible_v<BML::Bui::Frame>,
              "BML::Bui::Frame must remain callback-scoped and non-copyable");
static_assert(!std::is_move_constructible_v<BML::Bui::Frame>,
              "BML::Bui::Frame must remain callback-scoped and non-movable");

template <class T>
concept HasMenuNavigationPush = requires(T &frame) { frame.Push("page"); };
static_assert(!HasMenuNavigationPush<BML::Bui::Frame>,
              "Global UI draw frame must not expose Mod Menu page navigation");
static_assert(HasMenuNavigationPush<BML::Menu::PageContext>,
              "Mod Menu page draw context must expose page navigation");

std::atomic<std::uint64_t> g_TempCounter{1};

class CKEngineEnvironment final : public ::testing::Environment {
public:
    void SetUp() override {
        ASSERT_EQ(CK_OK, CKStartUp());
#if BML_ENABLE_ANGELSCRIPT && defined(BML_TEST_ANGELSCRIPT_PLUGIN_PATH)
        CKPluginManager *plugins = CKGetPluginManager();
        ASSERT_NE(nullptr, plugins);
        const std::string pluginPath = BML_TEST_ANGELSCRIPT_PLUGIN_PATH;
        if (std::filesystem::exists(pluginPath)) {
            ASSERT_EQ(CK_OK, plugins->RegisterPlugin(const_cast<char *>(pluginPath.c_str())));
        }
#endif
    }

    void TearDown() override { CKShutdown(); }
};

const ::testing::Environment *const g_CkEnv =
    ::testing::AddGlobalTestEnvironment(new CKEngineEnvironment);

class TestModManager final : public ModManager {
public:
    explicit TestModManager(CKContext *ctx) : ModManager(ctx) {}
    ModContext *Context() const noexcept { return m_ModContext; }
};

class HeadlessUiHost {
public:
    void SetUp() {
        m_PreviousCwd = std::filesystem::current_path();
        const auto id = g_TempCounter.fetch_add(1, std::memory_order_relaxed);
        m_WorkDir = std::filesystem::temp_directory_path() /
                    ("bml_ui_frame_protocol_" + std::to_string(id));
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

    ~HeadlessUiHost() { TearDown(); }

    void TearDown() {
        if (m_TornDown)
            return;
        m_TornDown = true;
        if (m_Manager) {
            if (auto *ctx = m_Manager->Context()) {
                (void)ctx->Shutdown();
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

    ModContext &Host() { return *m_Manager->Context(); }
    ModLoader &Loader() { return m_Manager->Context()->GetModLoader(); }
    CKContext *CK() { return m_CK; }
    const std::filesystem::path &WorkDir() const { return m_WorkDir; }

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

    InstalledNative InstallNativeMod(const char *id, const char *name) {
        return InstallNativeWithCallbacks(
            id, name, "UI protocol test mod",
            BML_ModCallbacksV2{sizeof(BML_ModCallbacksV2), nullptr, nullptr, nullptr, nullptr},
            &CreateDummyInstance, &DestroyDummyInstance);
    }

    template <class ModType>
    InstalledNative InstallCppMod(const char *id, const char *name) {
        return InstallNativeWithCallbacks(
            id, name, "C++ SDK OnGUI test mod", BML::Mod::Detail::Export<ModType>::Callbacks(),
            &BML::Mod::Detail::Export<ModType>::Create,
            &BML::Mod::Detail::Export<ModType>::Destroy);
    }

    InstalledNative InstallNativeWithCallbacks(const char *id,
                                               const char *name,
                                               const char *description,
                                               BML_ModCallbacksV2 callbacks,
                                               int(BML_CDECL *createFn)(BML_ModContextHandle,
                                                                        void **),
                                               void(BML_CDECL *destroyFn)(void *)) {
        auto state = std::make_unique<ModStorage>();
        state->Id = id;
        state->Name = name;
        state->Def = {sizeof(BML_ModDefinition),
                      state->Id.c_str(),
                      state->Name.c_str(),
                      "1.0.0",
                      "Test",
                      description,
                      BML_VERSION,
                      nullptr,
                      0,
                      0};
        state->Callbacks = callbacks;
        state->Interface = {
            BML_IFACE_HEADER(BML_ModInterfaceV2, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
            &state->Def,
            &state->Callbacks,
            createFn,
            destroyFn,
        };

        std::string diag;
        auto native = NativeMod::Query(&Host(), &state->Interface, diag);
        EXPECT_NE(native, nullptr) << diag;
        if (!native)
            return {};
        NativeMod *rawNative = native.get();
        ModRecord *record = &native->Registration();
        EXPECT_TRUE(Loader().RegisterModForTest(record, SelfModuleHandle()));
        Loader().AttachNativeModForTest(record, std::move(native));
        const BML_ModContextHandle ctx = Loader().IssueModContext(record);
        EXPECT_NE(ctx, 0u);
        EXPECT_EQ(BML_OK, rawNative->Create(ctx));
        Loader().AddActiveModForTest(record);
        EXPECT_EQ(BML_OK, rawNative->Load());
        m_Storage.push_back(std::move(state));
        return InstalledNative{record, rawNative, ctx};
    }

    void DispatchUiDraw(bool wantMouse = false, bool wantKeyboard = false) {
        Host().GetEventApi().DispatchUiDraw({0.0f, 0.0f}, {800.0f, 600.0f}, wantMouse,
                                            wantKeyboard);
    }

    void UnloadNativeMod(InstalledNative &mod) {
        if (!mod.Record || !mod.Native)
            return;
        mod.Native->Unload();
        EXPECT_TRUE(Loader().UnregisterModForTest(mod.Record));
        mod = {};
    }

private:
    static int BML_CDECL CreateDummyInstance(BML_ModContextHandle, void **outInstance) {
        if (!outInstance)
            return BML_ERROR_INVALID_PARAMETER;
        *outInstance = new int(1);
        return BML_OK;
    }

    static void BML_CDECL DestroyDummyInstance(void *instance) {
        delete static_cast<int *>(instance);
    }

    struct ModStorage {
        std::string Id;
        std::string Name;
        BML_ModDefinition Def{};
        BML_ModCallbacksV2 Callbacks{};
        BML_ModInterfaceV2 Interface{};
    };

    CKContext *m_CK = nullptr;
    TestModManager *m_Manager = nullptr;
    std::filesystem::path m_PreviousCwd;
    std::filesystem::path m_WorkDir;
    std::vector<std::unique_ptr<ModStorage>> m_Storage;
    bool m_TornDown = false;
};

template <class T>
const T *GetBuiltinInterface(const char *id, uint16_t major) {
    const void *raw = nullptr;
    EXPECT_EQ(BML_OK, BML_GetInterface(id, major, &raw));
    return static_cast<const T *>(raw);
}

void BML_CDECL RawUnregisteredImGuiCallback(const ImDrawList *, const ImDrawCmd *) {}

TEST(UiFrameProtocolTest, BorrowContextEnforcesThreadFrameOwnershipAndNesting) {
    HeadlessUiHost harness;
    harness.SetUp();
    auto modA = harness.InstallNativeMod("test.ui.owner_a", "OwnerA");
    auto modB = harness.InstallNativeMod("test.ui.owner_b", "OwnerB");

    const auto *events = GetBuiltinInterface<BML_EventInterface>(BML_EVENT_INTERFACE_ID,
                                                                 BML_EVENT_INTERFACE_MAJOR);
    const auto *imgui = GetBuiltinInterface<BML_ImGuiInterface>(BML_IMGUI_INTERFACE_ID,
                                                                BML_IMGUI_INTERFACE_MAJOR);
    const auto *bui =
        GetBuiltinInterface<BML_BuiInterface>(BML_BUI_INTERFACE_ID, BML_BUI_INTERFACE_MAJOR);
    ASSERT_NE(events, nullptr);
    ASSERT_NE(imgui, nullptr);
    ASSERT_NE(bui, nullptr);

    // Outside any UI frame: FROZEN on main thread, INVALID_HANDLE for zero token, WRONG_THREAD off game thread.
    void *ctxPtr = nullptr;
    EXPECT_EQ(BML_ERROR_FROZEN, imgui->BorrowContext(modA.Context, &ctxPtr));
    EXPECT_EQ(nullptr, ctxPtr);
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE,
              imgui->BorrowContextForFrame(modA.Context, BML_UI_FRAME_INVALID, &ctxPtr));

    auto offThreadOutside = std::async(std::launch::async, [&] {
        void *p = nullptr;
        return imgui->BorrowContext(modA.Context, &p);
    });
    EXPECT_EQ(BML_ERROR_WRONG_THREAD, offThreadOutside.get());

    struct State {
        HeadlessUiHost *Harness = nullptr;
        const BML_ImGuiInterface *ImGuiApi = nullptr;
        const BML_BuiInterface *BuiApi = nullptr;
        BML_ModContextHandle CtxA = 0;
        BML_ModContextHandle CtxB = 0;
        BML_UiFrame CapturedTokenA = BML_UI_FRAME_INVALID;
        BML_UiFrame CapturedTokenB = BML_UI_FRAME_INVALID;
        uint64_t FrameSeqA = 0;
        uint64_t FrameSeqB = 0;
        int NestedEventCalls = 0;
        int NestedBorrowCompatCode = BML_OK;
        int NestedBorrowFrameCode = BML_OK;
        bool NestedCurrentContextCleared = false;
        int WrongOwnerCode = BML_OK;
        int WrongThreadInsideCode = BML_OK;
        int CrossListenerTokenCode = BML_OK;
        int ResumedBorrowCode = BML_ERROR_FAIL;
        int ListenerACalls = 0;
        int ListenerBCalls = 0;
        const BML_EventInterface *Events = nullptr;
        BML_EventHandle NestedHandle = BML_EVENT_INVALID_HANDLE;
        int NestedReleaseCalls = 0;
        bool ReleaseContextCleared = false;
    } state{&harness, imgui, bui, modA.Context, modB.Context};
    state.Events = events;

    BML_GameEventSubscription nestedSub = BML_GAME_EVENT_SUBSCRIPTION_INIT;
    nestedSub.Event = BML_GAME_EVENT_START_LEVEL;
    nestedSub.UserData = &state;
    nestedSub.Callback = [](void *ud, BML_ModContextHandle ctx,
                            const BML_GameEventPayload *) -> int {
        auto &s = *static_cast<State *>(ud);
        ++s.NestedEventCalls;
        void *p = nullptr;
        s.NestedBorrowCompatCode = s.ImGuiApi->BorrowContext(ctx, &p);
        s.NestedBorrowFrameCode = s.ImGuiApi->BorrowContextForFrame(ctx, s.CapturedTokenA, &p);
        s.NestedCurrentContextCleared = (ImGui::GetCurrentContext() == nullptr);
        return BML_OK;
    };
    nestedSub.Release = [](void *ud) {
        auto &s = *static_cast<State *>(ud);
        ++s.NestedReleaseCalls;
        s.ReleaseContextCleared = ImGui::GetCurrentContext() == nullptr;
    };
    ASSERT_EQ(BML_OK, events->SubscribeGame(modA.Context, &nestedSub, &state.NestedHandle));

    BML_GUIEventSubscription drawSubA = BML_GUI_EVENT_SUBSCRIPTION_INIT;
    drawSubA.UserData = &state;
    drawSubA.Callback = [](void *ud, BML_ModContextHandle ctx, const BML_GUIEvent *ev) -> int {
        auto &s = *static_cast<State *>(ud);
        ++s.ListenerACalls;
        s.CapturedTokenA = ev->Frame;
        s.FrameSeqA = ev->FrameSequence;

        void *p1 = nullptr;
        void *p2 = nullptr;
        EXPECT_EQ(BML_OK, s.ImGuiApi->BorrowContextForFrame(ctx, ev->Frame, &p1));
        EXPECT_NE(nullptr, p1);
        EXPECT_EQ(BML_OK, s.ImGuiApi->BorrowContext(ctx, &p2));
        EXPECT_EQ(p1, p2);
        EXPECT_EQ(BML_OK, s.BuiApi->VerifyFrame(ctx, ev->Frame));

        // Wrong owner cannot borrow during owner A's callback.
        void *pWrong = nullptr;
        s.WrongOwnerCode = s.ImGuiApi->BorrowContextForFrame(s.CtxB, ev->Frame, &pWrong);
        EXPECT_EQ(BML_ERROR_INVALID_HANDLE, s.ImGuiApi->BorrowContext(s.CtxB, &pWrong));

        // Off-thread borrow while main thread is inside OnGUI must still return WRONG_THREAD.
        auto offThread = std::async(std::launch::async, [&] {
            void *pOff = nullptr;
            return s.ImGuiApi->BorrowContextForFrame(ctx, ev->Frame, &pOff);
        });
        s.WrongThreadInsideCode = offThread.get();

        // Dispatching a nested ordinary event suspends outer draw capability and clears context.
        s.Harness->Host().OnStartLevel();
        EXPECT_EQ(BML_OK, s.Events->Unsubscribe(ctx, s.NestedHandle));

        // Outer draw capability is restored after the nested event and release.
        void *pAfter = nullptr;
        s.ResumedBorrowCode = s.ImGuiApi->BorrowContextForFrame(ctx, ev->Frame, &pAfter);
        EXPECT_EQ(p1, pAfter);
        return BML_OK;
    };
    BML_EventHandle drawHandleA = BML_EVENT_INVALID_HANDLE;
    ASSERT_EQ(BML_OK, events->SubscribeGUI(modA.Context, &drawSubA, &drawHandleA));

    BML_GUIEventSubscription drawSubB = BML_GUI_EVENT_SUBSCRIPTION_INIT;
    drawSubB.UserData = &state;
    drawSubB.Callback = [](void *ud, BML_ModContextHandle ctx, const BML_GUIEvent *ev) -> int {
        auto &s = *static_cast<State *>(ud);
        ++s.ListenerBCalls;
        s.CapturedTokenB = ev->Frame;
        s.FrameSeqB = ev->FrameSequence;

        // Cached token from listener A must be rejected in listener B.
        void *pStale = nullptr;
        s.CrossListenerTokenCode = s.ImGuiApi->BorrowContextForFrame(ctx, s.CapturedTokenA, &pStale);

        void *pOwn = nullptr;
        EXPECT_EQ(BML_OK, s.ImGuiApi->BorrowContextForFrame(ctx, ev->Frame, &pOwn));
        EXPECT_NE(nullptr, pOwn);
        return BML_OK;
    };
    BML_EventHandle drawHandleB = BML_EVENT_INVALID_HANDLE;
    ASSERT_EQ(BML_OK, events->SubscribeGUI(modB.Context, &drawSubB, &drawHandleB));

    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();

    // After DispatchUiDraw returns (still before Render): cached tokens are expired, compat borrow is FROZEN.
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE,
              imgui->BorrowContextForFrame(modA.Context, state.CapturedTokenA, &ctxPtr));
    EXPECT_EQ(BML_ERROR_FROZEN, imgui->BorrowContext(modA.Context, &ctxPtr));
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());

    // After Render: cached tokens remain rejected as INVALID_HANDLE.
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE,
              imgui->BorrowContextForFrame(modA.Context, state.CapturedTokenA, &ctxPtr));
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE,
              imgui->BorrowContextForFrame(modB.Context, state.CapturedTokenB, &ctxPtr));

    EXPECT_EQ(1, state.ListenerACalls);
    EXPECT_EQ(1, state.ListenerBCalls);
    EXPECT_NE(0u, state.CapturedTokenA.Token);
    EXPECT_NE(0u, state.CapturedTokenB.Token);
    EXPECT_NE(state.CapturedTokenA.Token, state.CapturedTokenB.Token);
    EXPECT_EQ(state.FrameSeqA, state.FrameSeqB);
    EXPECT_EQ(1, state.NestedEventCalls);
    EXPECT_EQ(BML_ERROR_FROZEN, state.NestedBorrowCompatCode);
    EXPECT_EQ(BML_ERROR_FROZEN, state.NestedBorrowFrameCode);
    EXPECT_TRUE(state.NestedCurrentContextCleared);
    EXPECT_EQ(1, state.NestedReleaseCalls);
    EXPECT_TRUE(state.ReleaseContextCleared);
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, state.WrongOwnerCode);
    EXPECT_EQ(BML_ERROR_WRONG_THREAD, state.WrongThreadInsideCode);
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, state.CrossListenerTokenCode);
    EXPECT_EQ(BML_OK, state.ResumedBorrowCode);

    EXPECT_EQ(BML_OK, events->Unsubscribe(modA.Context, drawHandleA));
    EXPECT_EQ(BML_OK, events->Unsubscribe(modB.Context, drawHandleB));
    harness.UnloadNativeMod(modB);
    harness.UnloadNativeMod(modA);
}

TEST(UiFrameProtocolTest, UiDrawAndMenuPageShareFrameWithDistinctCapabilities) {
    HeadlessUiHost harness;
    harness.SetUp();
    auto mod = harness.InstallNativeMod("test.ui.shared_frame", "SharedFrame");

    const auto *events = GetBuiltinInterface<BML_EventInterface>(BML_EVENT_INTERFACE_ID,
                                                                 BML_EVENT_INTERFACE_MAJOR);
    const auto *menu = GetBuiltinInterface<BML_ModMenuInterfaceV2>(BML_MOD_MENU_INTERFACE_ID,
                                                                 BML_MOD_MENU_INTERFACE_MAJOR);
    const auto *imgui = GetBuiltinInterface<BML_ImGuiInterface>(BML_IMGUI_INTERFACE_ID,
                                                                BML_IMGUI_INTERFACE_MAJOR);
    ASSERT_NE(events, nullptr);
    ASSERT_NE(menu, nullptr);
    ASSERT_NE(imgui, nullptr);

    struct Probe {
        const BML_ImGuiInterface *ImGuiApi = nullptr;
        BML_ModContextHandle Ctx = 0;
        BML_UiFrame PageToken = BML_UI_FRAME_INVALID;
        BML_UiFrame DrawToken = BML_UI_FRAME_INVALID;
        uint64_t PageFrameSeq = 0;
        uint64_t DrawFrameSeq = 0;
        int PageBorrowCode = BML_ERROR_FAIL;
        int DrawBorrowCode = BML_ERROR_FAIL;
        int PageTokenInUiDrawCode = BML_OK;
    } probe{imgui, mod.Context};

    BML_ModMenuPage page{};
    page.StructSize = sizeof(page);
    page.Id = "settings";
    page.Label = "Settings";
    page.Description = "Test page";
    page.UserData = &probe;
    page.Flags = BML_MOD_MENU_PAGE_VISIBLE;
    page.Draw = [](void *ud, BML_ModMenuPageFrame *frame) -> int {
        auto &p = *static_cast<Probe *>(ud);
        EXPECT_GE(frame->StructSize, BML_MOD_MENU_PAGE_FRAME_2_1_SIZE);
        p.PageToken = frame->UiFrame;
        p.PageFrameSeq = Overlay::GetCurrentFrameSequence();
        void *rawCtx = nullptr;
        p.PageBorrowCode = p.ImGuiApi->BorrowContextForFrame(p.Ctx, frame->UiFrame, &rawCtx);
        EXPECT_NE(nullptr, rawCtx);
        frame->Action = BML_MOD_MENU_PAGE_BACK;
        return BML_OK;
    };
    ASSERT_EQ(BML_OK, menu->RegisterPage(mod.Context, &page));

    BML_GUIEventSubscription drawSub = BML_GUI_EVENT_SUBSCRIPTION_INIT;
    drawSub.UserData = &probe;
    drawSub.Callback = [](void *ud, BML_ModContextHandle ctx, const BML_GUIEvent *ev) -> int {
        auto &p = *static_cast<Probe *>(ud);
        p.DrawToken = ev->Frame;
        p.DrawFrameSeq = ev->FrameSequence;
        void *rawCtx = nullptr;
        p.PageTokenInUiDrawCode = p.ImGuiApi->BorrowContextForFrame(ctx, p.PageToken, &rawCtx);
        p.DrawBorrowCode = p.ImGuiApi->BorrowContextForFrame(ctx, ev->Frame, &rawCtx);
        EXPECT_NE(nullptr, rawCtx);
        return BML_OK;
    };
    BML_EventHandle drawHandle = BML_EVENT_INVALID_HANDLE;
    ASSERT_EQ(BML_OK, events->SubscribeGUI(mod.Context, &drawSub, &drawHandle));

    ModMenuModel model(harness.Host());
    model.OnOpen();
    std::optional<ModMenuOwner> menuOwner;
    for (const auto &summary : model.GetMods()) {
        if (summary.owner.id == "test.ui.shared_frame") {
            menuOwner = summary.owner;
            break;
        }
    }
    ASSERT_TRUE(menuOwner.has_value());
    const auto snapshot = harness.Host().GetModMenuPages().Snapshot("test.ui.shared_frame");
    ASSERT_EQ(1u, snapshot.pages.size());

    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    ModMenuPageNavigation nav{};
    EXPECT_EQ(BML_OK, model.DrawPage(*menuOwner, snapshot.pages.front().key, nav));
    EXPECT_EQ(BML_MOD_MENU_PAGE_BACK, nav.action);

    harness.DispatchUiDraw();
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());

    EXPECT_EQ(BML_OK, probe.PageBorrowCode);
    EXPECT_EQ(BML_OK, probe.DrawBorrowCode);
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, probe.PageTokenInUiDrawCode);
    EXPECT_NE(0u, probe.PageToken.Token);
    EXPECT_NE(0u, probe.DrawToken.Token);
    EXPECT_NE(probe.PageToken.Token, probe.DrawToken.Token);
    EXPECT_EQ(probe.PageFrameSeq, probe.DrawFrameSeq);

    EXPECT_EQ(BML_OK, events->Unsubscribe(mod.Context, drawHandle));
    EXPECT_EQ(BML_OK, menu->UnregisterPage(mod.Context, "settings"));
    harness.UnloadNativeMod(mod);
}

TEST(UiFrameProtocolTest, PerListenerRecoveryAndCorruptionDiscardWholeFrame) {
    HeadlessUiHost harness;
    harness.SetUp();
    auto mod1 = harness.InstallNativeMod("test.ui.faulty", "Faulty");
    auto mod2 = harness.InstallNativeMod("test.ui.healthy", "Healthy");

    const auto *events = GetBuiltinInterface<BML_EventInterface>(BML_EVENT_INTERFACE_ID,
                                                                 BML_EVENT_INTERFACE_MAJOR);
    const auto *imgui = GetBuiltinInterface<BML_ImGuiInterface>(BML_IMGUI_INTERFACE_ID,
                                                                BML_IMGUI_INTERFACE_MAJOR);
    ASSERT_NE(events, nullptr);
    ASSERT_NE(imgui, nullptr);

    struct State {
        const BML_ImGuiInterface *ImGuiApi = nullptr;
        bool CorruptFrame = false;
        int SecondListenerCalls = 0;
    } state{imgui};

    BML_GUIEventSubscription sub1 = BML_GUI_EVENT_SUBSCRIPTION_INIT;
    sub1.UserData = &state;
    sub1.Callback = [](void *ud, BML_ModContextHandle ctx, const BML_GUIEvent *ev) -> int {
        auto &s = *static_cast<State *>(ud);
        void *raw = nullptr;
        EXPECT_EQ(BML_OK, s.ImGuiApi->BorrowContextForFrame(ctx, ev->Frame, &raw));
        auto *prev = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(static_cast<ImGuiContext *>(raw));
        if (!s.CorruptFrame) {
            ImGui::PushID("leaked");
            ImGui::Begin("LeakedUiDrawWindow", nullptr, ImGuiWindowFlags_NoSavedSettings);
        } else {
            ImGui::EndFrame();
        }
        ImGui::SetCurrentContext(prev);
        return BML_OK;
    };
    BML_EventHandle h1 = BML_EVENT_INVALID_HANDLE;
    ASSERT_EQ(BML_OK, events->SubscribeGUI(mod1.Context, &sub1, &h1));

    BML_GUIEventSubscription sub2 = BML_GUI_EVENT_SUBSCRIPTION_INIT;
    sub2.UserData = &state;
    sub2.Callback = [](void *ud, BML_ModContextHandle, const BML_GUIEvent *) -> int {
        ++static_cast<State *>(ud)->SecondListenerCalls;
        return BML_OK;
    };
    BML_EventHandle h2 = BML_EVENT_INVALID_HANDLE;
    ASSERT_EQ(BML_OK, events->SubscribeGUI(mod2.Context, &sub2, &h2));

    // Frame 1: Recoverable stack leak -> recovered, listener 2 runs, frame publishes.
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_FALSE(Overlay::IsCurrentFrameCorrupted());
    EXPECT_EQ(1, state.SecondListenerCalls);
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_TRUE(Overlay::HasDrawDataReadyForTest());

    // Frame 2: Unrecoverable EndFrame() inside listener 1 -> aborts listener 2, discards whole frame.
    state.CorruptFrame = true;
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_TRUE(Overlay::IsCurrentFrameCorrupted());
    EXPECT_EQ("test.ui.faulty", Overlay::GetCorruptedFrameOwner());
    EXPECT_EQ(1, state.SecondListenerCalls);
    EXPECT_FALSE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_FALSE(Overlay::HasDrawDataReadyForTest());
    const auto capAfterDiscard = Overlay::GetPublishedCaptureSnapshot();
    EXPECT_FALSE(capAfterDiscard.WantCaptureMouse);
    EXPECT_FALSE(capAfterDiscard.WantCaptureKeyboard);

    // Frame 3: Clean frame after corruption recovers cleanly.
    EXPECT_EQ(BML_OK, events->Unsubscribe(mod1.Context, h1));
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_FALSE(Overlay::IsCurrentFrameCorrupted());
    EXPECT_EQ(2, state.SecondListenerCalls);
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_TRUE(Overlay::HasDrawDataReadyForTest());

    EXPECT_EQ(BML_OK, events->Unsubscribe(mod2.Context, h2));
    harness.UnloadNativeMod(mod2);
    harness.UnloadNativeMod(mod1);
}

TEST(UiFrameProtocolTest, DeferredDrawCommandsEnforceLifetimeMultiRenderAndCallbackValidation) {
    HeadlessUiHost harness;
    harness.SetUp();
    auto mod = harness.InstallNativeMod("test.ui.deferred", "Deferred");

    const auto *events = GetBuiltinInterface<BML_EventInterface>(BML_EVENT_INTERFACE_ID,
                                                                 BML_EVENT_INTERFACE_MAJOR);
    const auto *imgui = GetBuiltinInterface<BML_ImGuiInterface>(BML_IMGUI_INTERFACE_ID,
                                                                BML_IMGUI_INTERFACE_MAJOR);
    ASSERT_NE(events, nullptr);
    ASSERT_NE(imgui, nullptr);

    enum class Mode { Valid, ForeignCallback, UnregisteredRaw, ForgedTrampoline };

    struct DeferredState {
        const BML_ImGuiInterface *ImGuiApi = nullptr;
        Mode CurrentMode = Mode::Valid;
        int DrawCalls = 0;
        int ReleaseCalls = 0;
        int LastAddStatus = BML_OK;
    } state{imgui};

    BML_GUIEventSubscription sub = BML_GUI_EVENT_SUBSCRIPTION_INIT;
    sub.UserData = &state;
    sub.Callback = [](void *ud, BML_ModContextHandle ctx, const BML_GUIEvent *ev) -> int {
        auto &s = *static_cast<DeferredState *>(ud);
        void *raw = nullptr;
        EXPECT_EQ(BML_OK, s.ImGuiApi->BorrowContextForFrame(ctx, ev->Frame, &raw));
        auto *prev = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(static_cast<ImGuiContext *>(raw));
        ImDrawList *dl = ImGui::GetForegroundDrawList();

        if (s.CurrentMode == Mode::Valid) {
            BML_ImGuiDeferredDrawCommand cmd = BML_IMGUI_DEFERRED_DRAW_COMMAND_INIT;
            cmd.UserData = &s;
            cmd.Callback = [](void *userData, const void *, const void *) {
                ++static_cast<DeferredState *>(userData)->DrawCalls;
            };
            cmd.Release = [](void *userData) {
                ++static_cast<DeferredState *>(userData)->ReleaseCalls;
            };
            s.LastAddStatus = s.ImGuiApi->AddDeferredDrawCommand(ctx, ev->Frame, dl, &cmd);
        } else if (s.CurrentMode == Mode::ForeignCallback) {
            BML_ImGuiDeferredDrawCommand cmd = BML_IMGUI_DEFERRED_DRAW_COMMAND_INIT;
            cmd.UserData = &s;
            cmd.Callback = GateC1Test::ForeignDeferredDrawCallback();
            s.LastAddStatus = s.ImGuiApi->AddDeferredDrawCommand(ctx, ev->Frame, dl, &cmd);
        } else if (s.CurrentMode == Mode::UnregisteredRaw) {
            dl->AddCallback(&RawUnregisteredImGuiCallback, nullptr);
        } else if (s.CurrentMode == Mode::ForgedTrampoline) {
            BML_ImGuiDeferredDrawCommand cmd = BML_IMGUI_DEFERRED_DRAW_COMMAND_INIT;
            cmd.UserData = &s;
            cmd.Callback = [](void *userData, const void *, const void *) {
                ++static_cast<DeferredState *>(userData)->DrawCalls;
            };
            cmd.Release = [](void *userData) {
                ++static_cast<DeferredState *>(userData)->ReleaseCalls;
            };
            s.LastAddStatus = s.ImGuiApi->AddDeferredDrawCommand(ctx, ev->Frame, dl, &cmd);
            // Forge a second draw command reusing the host trampoline with an unregistered data pointer.
            ImDrawCallback trampoline = nullptr;
            for (int i = dl->CmdBuffer.Size - 1; i >= 0; --i) {
                if (dl->CmdBuffer[i].UserCallback != nullptr) {
                    trampoline = dl->CmdBuffer[i].UserCallback;
                    break;
                }
            }
            EXPECT_NE(trampoline, nullptr);
            if (trampoline) {
                int bogusPayload = 0;
                dl->AddCallback(trampoline, &bogusPayload);
            }
        }

        ImGui::SetCurrentContext(prev);
        return BML_OK;
    };
    BML_EventHandle handle = BML_EVENT_INVALID_HANDLE;
    ASSERT_EQ(BML_OK, events->SubscribeGUI(mod.Context, &sub, &handle));

    // 1. Zero-render retirement: published frame discarded before any render runs Release once.
    state.CurrentMode = Mode::Valid;
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_EQ(BML_OK, state.LastAddStatus);
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_TRUE(Overlay::HasPublishedContributor("test.ui.deferred"));
    EXPECT_EQ(0, state.DrawCalls);
    EXPECT_EQ(0, state.ReleaseCalls);
    EXPECT_TRUE(Overlay::ImGuiDiscardDrawDataForOwner("test.ui.deferred"));
    EXPECT_FALSE(Overlay::HasPublishedContributor("test.ui.deferred"));
    EXPECT_EQ(0, state.DrawCalls);
    EXPECT_EQ(1, state.ReleaseCalls);

    // 2. Repeated PostSpriteRender consumption (2x) + discard busy during render + single Release.
    state.DrawCalls = 0;
    state.ReleaseCalls = 0;
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_EQ(BML_OK, state.LastAddStatus);
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_TRUE(Overlay::ExecutePublishedDrawCallbacksForTest());
    EXPECT_TRUE(Overlay::ExecutePublishedDrawCallbacksForTest());
    EXPECT_EQ(2, state.DrawCalls);
    EXPECT_EQ(0, state.ReleaseCalls);

    {
        Overlay::ScopedRenderInFlightForTest renderInFlight;
        EXPECT_FALSE(Overlay::ImGuiDiscardDrawDataForOwner("test.ui.deferred"));
        EXPECT_EQ(0, state.ReleaseCalls);
    }

    EXPECT_TRUE(Overlay::ImGuiDiscardDrawDataForOwner("test.ui.deferred"));
    EXPECT_EQ(1, state.ReleaseCalls);

    // 3. Foreign module callback address is rejected with ACCESS_DENIED.
    state.CurrentMode = Mode::ForeignCallback;
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_EQ(BML_ERROR_ACCESS_DENIED, state.LastAddStatus);
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());

    // Rejecting a foreign callback must leave nothing to render or release.
    EXPECT_EQ(2, state.DrawCalls);
    EXPECT_EQ(1, state.ReleaseCalls);

    // 4. Unregistered raw ImDrawList::AddCallback causes frame submission rejection and discard.
    state.CurrentMode = Mode::UnregisteredRaw;
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_FALSE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_FALSE(Overlay::HasDrawDataReadyForTest());

    // 5. Forged trampoline pointer with unregistered userdata is rejected and releases valid records once.
    state.CurrentMode = Mode::ForgedTrampoline;
    state.DrawCalls = 0;
    state.ReleaseCalls = 0;
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_EQ(BML_OK, state.LastAddStatus);
    EXPECT_FALSE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_FALSE(Overlay::HasDrawDataReadyForTest());
    EXPECT_EQ(0, state.DrawCalls);
    EXPECT_EQ(1, state.ReleaseCalls);

    // 6. StopRuntime returns busy while a published deferred frame is rendering in flight,
    // blocks subsequent frame production, and releases cleanly once render completes.
    state.CurrentMode = Mode::Valid;
    state.DrawCalls = 0;
    state.ReleaseCalls = 0;
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_EQ(BML_OK, state.LastAddStatus);
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
    {
        Overlay::ScopedRenderInFlightForTest renderInFlight;
        EXPECT_FALSE(harness.Host().StopRuntime());
        EXPECT_EQ(0, state.ReleaseCalls);
    }
    EXPECT_FALSE(Overlay::BeginHeadlessFrameForTest());
    EXPECT_TRUE(Overlay::ImGuiDiscardDrawDataForOwner("test.ui.deferred"));
    EXPECT_EQ(1, state.ReleaseCalls);

    EXPECT_EQ(BML_OK, events->Unsubscribe(mod.Context, handle));
    harness.UnloadNativeMod(mod);
}

TEST(UiFrameProtocolTest, PublishedCaptureSnapshotInitializesAndResetsOnDiscardAndWorldReset) {
    HeadlessUiHost harness;
    harness.SetUp();
    const auto *ui =
        GetBuiltinInterface<BML_UIInterfaceV2>(BML_UI_INTERFACE_ID, BML_UI_INTERFACE_MAJOR);
    ASSERT_NE(ui, nullptr);

    BML_UIInputCapture cap = BML_UI_INPUT_CAPTURE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadInputCapture(&cap));
    EXPECT_EQ(0u, cap.WantCaptureMouse);
    EXPECT_EQ(0u, cap.WantCaptureKeyboard);

    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    {
        Overlay::ImGuiContextScope scope;
        ImGuiIO &io = ImGui::GetIO();
        io.WantCaptureMouse = true;
        io.WantCaptureKeyboard = true;
    }
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());

    cap = BML_UI_INPUT_CAPTURE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadInputCapture(&cap));
    EXPECT_EQ(1u, cap.WantCaptureMouse);
    EXPECT_EQ(1u, cap.WantCaptureKeyboard);

    EXPECT_TRUE(Overlay::ImGuiDiscardDrawData());
    cap = BML_UI_INPUT_CAPTURE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadInputCapture(&cap));
    EXPECT_EQ(0u, cap.WantCaptureMouse);
    EXPECT_EQ(0u, cap.WantCaptureKeyboard);

    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    {
        Overlay::ImGuiContextScope scope;
        ImGui::GetIO().WantCaptureMouse = true;
    }
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
    harness.Host().ResetVirtoolsWorld();
    cap = BML_UI_INPUT_CAPTURE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadInputCapture(&cap));
    EXPECT_EQ(0u, cap.WantCaptureMouse);
    EXPECT_EQ(0u, cap.WantCaptureKeyboard);
}

TEST(UiFrameProtocolTest, HudOverridesAndMenuSceneResponsibilitiesFollowContract) {
    HeadlessUiHost harness;
    harness.SetUp();
    auto modA = harness.InstallNativeMod("test.hud.owner_a", "HudOwnerA");
    auto modB = harness.InstallNativeMod("test.hud.owner_b", "HudOwnerB");

    const auto *ui =
        GetBuiltinInterface<BML_UIInterfaceV2>(BML_UI_INTERFACE_ID, BML_UI_INTERFACE_MAJOR);
    const auto *speedrun = GetBuiltinInterface<BML_SpeedrunInterfaceV2>(
        BML_SPEEDRUN_INTERFACE_ID, BML_SPEEDRUN_INTERFACE_MAJOR);
    const auto *menu = GetBuiltinInterface<BML_ModMenuInterfaceV2>(BML_MOD_MENU_INTERFACE_ID,
                                                                 BML_MOD_MENU_INTERFACE_MAJOR);
    const auto *scene = GetBuiltinInterface<BML_SceneInterface>(BML_SCENE_INTERFACE_ID,
                                                                BML_SCENE_INTERFACE_MAJOR);
    ASSERT_NE(ui, nullptr);
    ASSERT_NE(speedrun, nullptr);
    ASSERT_NE(menu, nullptr);
    ASSERT_NE(scene, nullptr);

    // 1. SetHUDMode updates persistent configured mode only.
    ASSERT_EQ(BML_OK, ui->SetHUDMode(modA.Context, BML_UI_HUD_TITLE));
    BML_UIHUDState hud = BML_UI_HUD_STATE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadHUDState(&hud));
    EXPECT_EQ(BML_UI_HUD_TITLE, hud.ConfiguredMode);
    EXPECT_EQ(BML_UI_HUD_TITLE, hud.EffectiveMode);

    // 2. Owner A temporary FPS override does not alter configured mode.
    ASSERT_EQ(BML_OK, ui->SetHUDElementOverride(modA.Context, BML_UI_HUD_FPS, 1u));
    hud = BML_UI_HUD_STATE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadHUDState(&hud));
    EXPECT_EQ(BML_UI_HUD_TITLE, hud.ConfiguredMode);
    EXPECT_EQ(BML_UI_HUD_TITLE | BML_UI_HUD_FPS, hud.EffectiveMode);

    // 3. Owner B overrides same bit -> last active override wins.
    ASSERT_EQ(BML_OK, ui->SetHUDElementOverride(modB.Context, BML_UI_HUD_FPS, 0u));
    hud = BML_UI_HUD_STATE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadHUDState(&hud));
    EXPECT_EQ(BML_UI_HUD_TITLE, hud.ConfiguredMode);
    EXPECT_EQ(BML_UI_HUD_TITLE, hud.EffectiveMode);

    // 4. SetHUDMode updates config without discarding active temporary overrides.
    ASSERT_EQ(BML_OK, ui->SetHUDMode(modA.Context, 0));
    hud = BML_UI_HUD_STATE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadHUDState(&hud));
    EXPECT_EQ(0, hud.ConfiguredMode);
    EXPECT_EQ(0, hud.EffectiveMode);

    // 5. Clearing Owner B's override restores Owner A's active override.
    ASSERT_EQ(BML_OK, ui->ClearHUDElementOverride(modB.Context, BML_UI_HUD_FPS));
    hud = BML_UI_HUD_STATE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadHUDState(&hud));
    EXPECT_EQ(0, hud.ConfiguredMode);
    EXPECT_EQ(BML_UI_HUD_FPS, hud.EffectiveMode);

    // 6. Speedrun timer visibility shares the per-(owner, bit) override stack without writing config.
    ASSERT_EQ(BML_OK, speedrun->SetTimerVisible(modB.Context, 1u));
    hud = BML_UI_HUD_STATE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadHUDState(&hud));
    EXPECT_EQ(0, hud.ConfiguredMode);
    EXPECT_EQ(BML_UI_HUD_FPS | BML_UI_HUD_SR, hud.EffectiveMode);
    ASSERT_EQ(BML_OK, speedrun->ClearTimerVisibleOverride(modB.Context));
    hud = BML_UI_HUD_STATE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadHUDState(&hud));
    EXPECT_EQ(BML_UI_HUD_FPS, hud.EffectiveMode);

    // 7. Unloading Owner A automatically removes its temporary overrides.
    harness.UnloadNativeMod(modA);
    hud = BML_UI_HUD_STATE_INIT;
    ASSERT_EQ(BML_OK, ui->ReadHUDState(&hud));
    EXPECT_EQ(0, hud.ConfiguredMode);
    EXPECT_EQ(0, hud.EffectiveMode);

    // Invalid element bit / value rejection.
    EXPECT_EQ(BML_ERROR_INVALID_PARAMETER,
              ui->SetHUDElementOverride(modB.Context, BML_UI_HUD_TITLE | BML_UI_HUD_FPS, 1u));
    EXPECT_EQ(BML_ERROR_INVALID_PARAMETER,
              ui->SetHUDElementOverride(modB.Context, BML_UI_HUD_TITLE, 2u));
    EXPECT_EQ(BML_ERROR_INVALID_PARAMETER, ui->SetHUDMode(modB.Context, 0x100));

    // 8. Menu open/close lives on bml.mod-menu.v2 and defers opening to the next host tick.
    EXPECT_EQ(BML_OK, menu->OpenModsMenu(modB.Context));
    EXPECT_EQ(BML_OK, menu->CloseModsMenu(modB.Context));
    EXPECT_EQ(BML_ERROR_UNAVAILABLE, menu->OpenMapMenu(modB.Context));
    EXPECT_EQ(BML_OK, menu->CloseMapMenu(modB.Context));
    EXPECT_EQ(BML_ERROR_INVALID_HANDLE, menu->OpenModsMenu(0));

    // 9. Scene render controls reject invalid parameters and report UNAVAILABLE without RenderHook.
    EXPECT_EQ(BML_ERROR_UNAVAILABLE, scene->SkipNextRender(modB.Context));
    EXPECT_EQ(BML_ERROR_INVALID_PARAMETER, scene->SetWidescreenAdjustment(modB.Context, 2u));
    EXPECT_EQ(BML_ERROR_UNAVAILABLE, scene->SetWidescreenAdjustment(modB.Context, 1u));

    harness.UnloadNativeMod(modB);
}

TEST(UiFrameProtocolTest, ModMenuOpenDefersCommitUntilNextHostTick) {
    HeadlessUiHost harness;
    harness.SetUp();
    ModMenu modMenu(harness.Host());

    EXPECT_FALSE(modMenu.IsOpen());
    EXPECT_FALSE(modMenu.IsPendingOpen());
    EXPECT_TRUE(modMenu.Open());
    EXPECT_TRUE(modMenu.IsPendingOpen());

    // Same host tick: deferred open must remain pending and not commit yet.
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    {
        Overlay::ImGuiContextScope scope;
        modMenu.OnUiDraw();
    }
    EXPECT_TRUE(modMenu.IsPendingOpen());
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());

    // Next host tick: deferred open commits cleanly.
    harness.Host().AdvanceHostTickSequence();
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    {
        Overlay::ImGuiContextScope scope;
        modMenu.OnUiDraw();
    }
    EXPECT_FALSE(modMenu.IsPendingOpen());
    EXPECT_TRUE(modMenu.IsOpen());
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());

    EXPECT_TRUE(modMenu.Close());
    EXPECT_FALSE(modMenu.IsOpen());
    EXPECT_FALSE(modMenu.IsPendingOpen());
}

TEST(UiFrameProtocolTest, CppModOnGuiVirtualAndImGuiContextScopeWorkCleanly) {
    HeadlessUiHost harness;
    harness.SetUp();

    struct Counters {
        int VirtualCalls = 0;
        int WithContextCalls = 0;
        int ZeroArgCalls = 0;
        int CtxOnlyCalls = 0;
        int FrameOnlyCalls = 0;
        int OutsideScopeStatus = BML_OK;
    };
    static Counters *gCounters = nullptr;
    Counters counters;
    gCounters = &counters;

    class GuiOnlyMod final : public BML::Mod::Instance {
    public:
        // Intentionally does NOT override OnLoad; Export<T> must still wire OnGUI.
        void OnProcess(const BML::Context &ctx) override {
            BML::ImGui::ContextScope scope(ctx);
            gCounters->OutsideScopeStatus = scope.Status();
            EXPECT_FALSE(scope);
        }

        void OnGUI(const BML::Context &ctx, BML::Bui::Frame &frame) override {
            ++gCounters->VirtualCalls;
            EXPECT_TRUE(frame.IsValid());
            auto res = BML::ImGui::WithContext(frame, [&] {
                ++gCounters->WithContextCalls;
                if (ImGui::Begin("CppOnGuiMod", nullptr, ImGuiWindowFlags_NoSavedSettings))
                    ImGui::TextUnformatted("auto-bound");
                ImGui::End();
            });
            EXPECT_EQ(BML_OK, res.Code());

            if (!m_RegisteredExtras) {
                m_RegisteredExtras = true;
                EXPECT_TRUE(bool(ctx.Events().OnGUI([] { ++gCounters->ZeroArgCalls; })));
                EXPECT_TRUE(bool(ctx.Events().OnGUI([](const BML::Context &c) {
                    EXPECT_TRUE(c.IsValid());
                    ++gCounters->CtxOnlyCalls;
                })));
                EXPECT_TRUE(bool(ctx.Events().OnGUI([](BML::Bui::Frame &f) {
                    EXPECT_TRUE(f.IsValid());
                    ++gCounters->FrameOnlyCalls;
                })));
            }
        }

    private:
        bool m_RegisteredExtras = false;
    };

    static_assert(BML::Mod::Detail::Export<GuiOnlyMod>::Callbacks().OnLoad != nullptr);

    auto mod = harness.InstallCppMod<GuiOnlyMod>("test.cpp.ongui", "CppOnGuiMod");
    ASSERT_NE(mod.Native, nullptr);

    ASSERT_NE(mod.Native->Callbacks().OnProcess, nullptr);
    harness.Loader().InvokeAs(mod.Record, [&] {
        EXPECT_EQ(BML_OK,
                  mod.Native->Callbacks().OnProcess(mod.Native->Instance(), mod.Context));
    });
    EXPECT_EQ(BML_ERROR_FROZEN, counters.OutsideScopeStatus);

    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_EQ(1, counters.VirtualCalls);
    EXPECT_EQ(1, counters.WithContextCalls);
    EXPECT_EQ(0, counters.ZeroArgCalls);

    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_EQ(2, counters.VirtualCalls);
    EXPECT_EQ(2, counters.WithContextCalls);
    EXPECT_EQ(1, counters.ZeroArgCalls);
    EXPECT_EQ(1, counters.CtxOnlyCalls);
    EXPECT_EQ(1, counters.FrameOnlyCalls);

    harness.UnloadNativeMod(mod);
    EXPECT_FALSE(Overlay::HasPublishedContributor("test.cpp.ongui"));

    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_EQ(2, counters.VirtualCalls);
    EXPECT_EQ(1, counters.ZeroArgCalls);
    gCounters = nullptr;
}

#if BML_ENABLE_ANGELSCRIPT
TEST(UiFrameProtocolTest, ScriptUiDrawEnforcesVmFrameGuardAndSuspendsOnNestedCallbacks) {
    HeadlessUiHost harness;
    harness.SetUp();
    ASSERT_TRUE(BML_TryRegisterAngelScriptBindings(&harness.Host()));

    const auto scriptDir = harness.WorkDir() / "as_ui_guard_mod";
    std::filesystem::create_directories(scriptDir);
    const auto scriptFile = scriptDir / "UiGuard.mod.as";
    {
        std::ofstream out(scriptFile, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.good());
        out << R"AS([bml.mod id="test.ui.guard.as" name="UiGuardAS" version="1.0.0" author="Test"]
class UiGuardMod {
    bool processDrawAllowed = true;
    bool nestedDrawAllowed = true;
    bool nestedCmdDrawAllowed = true;
    bool uiDrawValid = false;
    bool uiDrawAllowed = false;
    bool uiDrawResumed = false;
    uint64 seenFrameSeq = 0;

    void OnLoad(const BML::Context &in ctx) {
        ctx.Events().OnStartLevel(BML::EventCallback(this.OnNestedEvent));
        ctx.Events().OnGUI(BML::GUICallback(this.OnGUI));
        ctx.Commands().Register("nested_ui_cmd", "Nested command during OnGUI",
                                BML::CommandHandler(this.OnNestedCommand));
    }

    void OnProcess(const BML::Context &in ctx) {
        processDrawAllowed = ImGui::Begin("BlockedInProcess");
        if (processDrawAllowed)
            ImGui::End();
        ctx.DataShare().SetBool("ui.guard.process_allowed", processDrawAllowed);
    }

    void OnNestedEvent(const BML::Context &in ctx) {
        nestedDrawAllowed = ImGui::Begin("BlockedInNested");
        if (nestedDrawAllowed)
            ImGui::End();
        ctx.DataShare().SetBool("ui.guard.nested_allowed", nestedDrawAllowed);
    }

    int OnNestedCommand(const BML::CommandCall &in call) {
        nestedCmdDrawAllowed = ImGui::Begin("BlockedInNestedCmd");
        if (nestedCmdDrawAllowed)
            ImGui::End();
        BML::Context ctx;
        if (call.BorrowContext(ctx))
            ctx.DataShare().SetBool("ui.guard.nested_cmd_allowed", nestedCmdDrawAllowed);
        return 0;
    }

    void OnGUI(const BML::Context &in ctx, BML::UiFrame &inout frame) {
        uiDrawValid = frame.IsValid();
        seenFrameSeq = frame.FrameSequence;
        uiDrawAllowed = ImGui::Begin("AllowedInOnGUI");
        if (uiDrawAllowed) {
            ImGui::TextUnformatted("inside frame");
            ImGui::End();
        }
        int cmdStatus = -1;
        ctx.Commands().Execute("nested_ui_cmd", cmdStatus);
        uiDrawResumed = ImGui::Begin("ResumedAfterNestedCmd");
        if (uiDrawResumed) {
            ImGui::TextUnformatted("resumed");
            ImGui::End();
        }
        ctx.DataShare().SetBool("ui.guard.frame_valid", uiDrawValid);
        ctx.DataShare().SetUInt64("ui.guard.frame_seq", seenFrameSeq);
        ctx.DataShare().SetBool("ui.guard.draw_allowed", uiDrawAllowed);
        ctx.DataShare().SetBool("ui.guard.draw_resumed", uiDrawResumed);
    }
}
)AS";
    }

    BML::ScriptModDefinition def;
    def.Id = "test.ui.guard.as";
    def.Name = "UiGuardAS";
    def.Version = "1.0.0";
    def.Author = "Test";
    def.ClassName = "UiGuardMod";

    BML::ScriptModEntry entry;
    entry.RootDirectory = scriptDir.string();
    entry.EntryPath = scriptFile.string();

    BML::ScriptModRuntime runtime("test.ui.guard.as");
    BML::ScriptDiagnostic diag;
    {
        std::ifstream in(scriptFile, std::ios::binary);
        std::string code((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        ASSERT_TRUE(runtime.LoadModuleFromCode(harness.CK(), code, scriptFile.string(), diag))
            << diag.Message;
    }

    auto scriptMod =
        std::make_unique<BML::ScriptMod>(&harness.Host(), def, entry, std::move(runtime));
    ASSERT_TRUE(harness.Loader().RegisterModForTest(&scriptMod->Registration()));
    struct ScriptGuard {
        HeadlessUiHost &Harness;
        std::unique_ptr<BML::ScriptMod> &Mod;
        bool Active = true;
        ~ScriptGuard() {
            if (Active && Mod) {
                Mod->OnUnload();
                (void)Harness.Loader().UnregisterModForTest(&Mod->Registration());
                Mod.reset();
            }
            (void)BML_UnregisterAngelScriptBindings(&Harness.Host());
        }
    } guard{harness, scriptMod};

    harness.Loader().AddActiveModForTest(&scriptMod->Registration());
    scriptMod->OnLoad();
    ASSERT_TRUE(scriptMod->IsLoaded()) << scriptMod->GetLastDiagnostic();

    // 1. OnProcess runs outside any ImGui frame -> ImGui::Begin blocked at VM boundary.
    scriptMod->OnProcess();
    EXPECT_TRUE(scriptMod->IsLoaded()) << scriptMod->GetLastDiagnostic();

    // 2. Active OnGUI frame -> ImGui::Begin succeeds and UiFrame is valid.
    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_TRUE(scriptMod->IsLoaded()) << scriptMod->GetLastDiagnostic();
    EXPECT_TRUE(Overlay::HasPublishedContributor("test.ui.guard.as"));

    // 3. Nested ordinary event while ImGui frame is open -> ImGui::Begin blocked by ScopedSuspendUiDraw.
    harness.Host().OnStartLevel();
    EXPECT_TRUE(scriptMod->IsLoaded()) << scriptMod->GetLastDiagnostic();

    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_TRUE(Overlay::HasPublishedContributor("test.ui.guard.as"));

    auto *share = harness.Host().GetDataShare("BML");
    ASSERT_NE(share, nullptr);
    auto readBool = [&](const char *key) {
        uint8_t v = 2;
        size_t full = 0;
        EXPECT_EQ(1, BML_DataShare_CopyEx(share, key, &v, sizeof(v), &full));
        return v != 0;
    };
    uint64_t seq = 0;
    size_t seqFull = 0;
    EXPECT_EQ(1, BML_DataShare_CopyEx(share, "ui.guard.frame_seq", &seq, sizeof(seq), &seqFull));

    EXPECT_FALSE(readBool("ui.guard.process_allowed"));
    EXPECT_FALSE(readBool("ui.guard.nested_allowed"));
    EXPECT_FALSE(readBool("ui.guard.nested_cmd_allowed"));
    EXPECT_TRUE(readBool("ui.guard.frame_valid"));
    EXPECT_TRUE(readBool("ui.guard.draw_allowed"));
    EXPECT_TRUE(readBool("ui.guard.draw_resumed"));
    EXPECT_GT(seq, 0u);

    // 4. Unloading the script mod discards its published draw data cleanly.
    scriptMod->OnUnload();
    EXPECT_TRUE(harness.Loader().UnregisterModForTest(&scriptMod->Registration()));
    EXPECT_FALSE(Overlay::HasPublishedContributor("test.ui.guard.as"));
    scriptMod.reset();
    guard.Active = false;
    EXPECT_TRUE(BML_UnregisterAngelScriptBindings(&harness.Host()));
}

TEST(UiFrameProtocolTest, ScriptEntryOnGuiAutoBindsAvoidsDuplicatesAndRejectsAmbiguity) {
    HeadlessUiHost harness;
    harness.SetUp();
    ASSERT_TRUE(BML_TryRegisterAngelScriptBindings(&harness.Host()));
    struct BindingsGuard {
        HeadlessUiHost &Harness;
        ~BindingsGuard() { (void)BML_UnregisterAngelScriptBindings(&Harness.Host()); }
    } bindingsGuard{harness};

    auto loadScript = [&](const char *id, const char *className, const char *code) {
        const auto dir = harness.WorkDir() / id;
        std::filesystem::create_directories(dir);
        const auto file = dir / "Entry.mod.as";
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            EXPECT_TRUE(out.good());
            out << code;
        }
        BML::ScriptModDefinition def;
        def.Id = id;
        def.Name = className;
        def.Version = "1.0.0";
        def.Author = "Test";
        def.ClassName = className;

        BML::ScriptModEntry entry;
        entry.RootDirectory = dir.string();
        entry.EntryPath = file.string();

        BML::ScriptModRuntime runtime(id);
        BML::ScriptDiagnostic diag;
        EXPECT_TRUE(runtime.LoadModuleFromCode(harness.CK(), code, file.string(), diag))
            << diag.Message;
        auto mod = std::make_unique<BML::ScriptMod>(&harness.Host(), def, entry, std::move(runtime));
        EXPECT_TRUE(harness.Loader().RegisterModForTest(&mod->Registration()));
        harness.Loader().AddActiveModForTest(&mod->Registration());
        mod->OnLoad();
        return mod;
    };

    auto unloadScript = [&](std::unique_ptr<BML::ScriptMod> &mod) {
        if (!mod)
            return;
        mod->OnUnload();
        EXPECT_TRUE(harness.Loader().UnregisterModForTest(&mod->Registration()));
        mod.reset();
    };

    // 1. Minimal script with NO OnLoad and 1-arg public OnGUI(ctx) auto-binds and draws cleanly.
    auto modMinimal = loadScript("test.ui.entry.minimal", "MinimalGuiMod", R"AS(
[bml.mod id="test.ui.entry.minimal" name="MinimalGuiMod" version="1.0.0" author="Test"]
class MinimalGuiMod {
    int count = 0;
    void OnGUI(const BML::Context &in ctx) {
        if (ImGui::Begin("MinimalEntryOnGUI")) {
            ++count;
            ImGui::TextUnformatted("auto");
        }
        ImGui::End();
        ctx.DataShare().SetInt("ui.entry.minimal.count", count);
    }
}
)AS");
    ASSERT_TRUE(modMinimal->IsLoaded()) << modMinimal->GetLastDiagnostic();

    // 1b. Minimal script with NO OnLoad and 2-arg public OnGUI(ctx, frame) auto-binds and sees valid UiFrame.
    auto modWithFrame = loadScript("test.ui.entry.withframe", "WithFrameGuiMod", R"AS(
[bml.mod id="test.ui.entry.withframe" name="WithFrameGuiMod" version="1.0.0" author="Test"]
class WithFrameGuiMod {
    int count = 0;
    void OnGUI(const BML::Context &in ctx, BML::UiFrame &inout frame) {
        if (frame.IsValid() && frame.FrameSequence > 0 && ImGui::Begin("WithFrameEntryOnGUI")) {
            ++count;
            ImGui::TextUnformatted("auto-frame");
        }
        ImGui::End();
        ctx.DataShare().SetInt("ui.entry.withframe.count", count);
    }
}
)AS");
    ASSERT_TRUE(modWithFrame->IsLoaded()) << modWithFrame->GetLastDiagnostic();

    // 2. Public OnGUI(ctx, frame) ALSO explicitly subscribed in OnLoad must fire ONCE (no duplicate),
    //    plus an extra no-frame ctx.Events().OnGUI(EventCallback) listener fires cleanly.
    auto modNoDup = loadScript("test.ui.entry.nodup", "NoDupGuiMod", R"AS(
[bml.mod id="test.ui.entry.nodup" name="NoDupGuiMod" version="1.0.0" author="Test"]
class NoDupGuiMod {
    int mainCount = 0;
    int extraCount = 0;
    void OnLoad(const BML::Context &in ctx) {
        ctx.Events().OnGUI(BML::GUICallback(this.OnGUI));
        ctx.Events().OnGUI(BML::EventCallback(this.ExtraGui));
    }
    void OnGUI(const BML::Context &in ctx, BML::UiFrame &inout frame) {
        if (frame.IsValid() && ImGui::Begin("NoDupMain")) {
            ++mainCount;
        }
        ImGui::End();
        ctx.DataShare().SetInt("ui.entry.nodup.main", mainCount);
    }
    private void ExtraGui(const BML::Context &in ctx) {
        if (ImGui::Begin("NoDupExtra")) {
            ++extraCount;
        }
        ImGui::End();
        ctx.DataShare().SetInt("ui.entry.nodup.extra", extraCount);
    }
}
)AS");
    ASSERT_TRUE(modNoDup->IsLoaded()) << modNoDup->GetLastDiagnostic();

    // 3. Subscribing this.OnGUI to a non-GUI event must NOT suppress entry OnGUI auto-binding.
    auto modOtherEvent = loadScript("test.ui.entry.otherevent", "OtherEventGuiMod", R"AS(
[bml.mod id="test.ui.entry.otherevent" name="OtherEventGuiMod" version="1.0.0" author="Test"]
class OtherEventGuiMod {
    int count = 0;
    void OnLoad(const BML::Context &in ctx) {
        ctx.Events().OnStartLevel(BML::EventCallback(this.OnGUI));
    }
    void OnGUI(const BML::Context &in ctx) {
        if (ImGui::Begin("OtherEventAutoOnGUI")) {
            ++count;
        }
        ImGui::End();
        ctx.DataShare().SetInt("ui.entry.otherevent.count", count);
    }
}
)AS");
    ASSERT_TRUE(modOtherEvent->IsLoaded()) << modOtherEvent->GetLastDiagnostic();

    // 4. A const public OnGUI method is unsupported: warns cleanly instead of failing load.
    auto modConstGui = loadScript("test.ui.entry.constgui", "ConstGuiMod", R"AS(
[bml.mod id="test.ui.entry.constgui" name="ConstGuiMod" version="1.0.0" author="Test"]
class ConstGuiMod {
    void OnGUI(const BML::Context &in ctx) const {}
}
)AS");
    ASSERT_TRUE(modConstGui->IsLoaded()) << modConstGui->GetLastDiagnostic();
    EXPECT_NE(modConstGui->GetLastDiagnostic().find("unsupported signature"), std::string::npos);

    // 5. Declaring BOTH public OnGUI overloads fails load BEFORE OnLoad runs.
    auto modAmbiguous = loadScript("test.ui.entry.ambiguous", "AmbiguousGuiMod", R"AS(
[bml.mod id="test.ui.entry.ambiguous" name="AmbiguousGuiMod" version="1.0.0" author="Test"]
class AmbiguousGuiMod {
    void OnLoad(const BML::Context &in ctx) {
        ctx.DataShare().SetInt("ui.entry.ambiguous.onload_ran", 1);
    }
    void OnGUI(const BML::Context &in ctx) {}
    void OnGUI(const BML::Context &in ctx, BML::UiFrame &inout frame) {}
}
)AS");
    EXPECT_FALSE(modAmbiguous->IsLoaded());
    EXPECT_NE(modAmbiguous->GetLastDiagnostic().find("multiple public OnGUI"), std::string::npos);

    ASSERT_TRUE(Overlay::BeginHeadlessFrameForTest());
    harness.DispatchUiDraw();
    EXPECT_TRUE(Overlay::RenderHeadlessFrameForTest());
    EXPECT_TRUE(modMinimal->IsLoaded()) << modMinimal->GetLastDiagnostic();
    EXPECT_TRUE(modWithFrame->IsLoaded()) << modWithFrame->GetLastDiagnostic();
    EXPECT_TRUE(modNoDup->IsLoaded()) << modNoDup->GetLastDiagnostic();
    EXPECT_TRUE(modOtherEvent->IsLoaded()) << modOtherEvent->GetLastDiagnostic();
    EXPECT_TRUE(modConstGui->IsLoaded()) << modConstGui->GetLastDiagnostic();

    auto *share = harness.Host().GetDataShare("BML");
    ASSERT_NE(share, nullptr);
    auto readInt = [&](const char *key) {
        int32_t v = -1;
        size_t full = 0;
        EXPECT_EQ(1, BML_DataShare_CopyEx(share, key, &v, sizeof(v), &full));
        return v;
    };
    EXPECT_EQ(1, readInt("ui.entry.minimal.count"));
    EXPECT_EQ(1, readInt("ui.entry.withframe.count"));
    EXPECT_EQ(1, readInt("ui.entry.nodup.main"));
    EXPECT_EQ(1, readInt("ui.entry.nodup.extra"));
    EXPECT_EQ(1, readInt("ui.entry.otherevent.count"));

    int32_t ambigOnLoad = 0;
    size_t ambigFull = 0;
    EXPECT_EQ(0, BML_DataShare_CopyEx(share, "ui.entry.ambiguous.onload_ran", &ambigOnLoad,
                                      sizeof(ambigOnLoad), &ambigFull));

    unloadScript(modAmbiguous);
    unloadScript(modConstGui);
    unloadScript(modOtherEvent);
    unloadScript(modNoDup);
    unloadScript(modWithFrame);
    unloadScript(modMinimal);
}
#endif

} // namespace
