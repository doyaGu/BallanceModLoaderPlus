#include "BML/Mod.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

struct MockHostState {
    std::string OwnerId = "test.runtime";
    BML_ModHandle OwnerHandle = 42;
    std::string LogDir = "/tmp/bml-test";
    std::string ResourceText = "alpha\0beta";
    bool ForceReadResourceError = false;
    std::vector<std::pair<uint32_t, std::string>> Logs;
    std::vector<BML_ModInfo> Mods;
    std::vector<BML_ModDefinition> ModDefs;
    std::vector<std::vector<BML_ModDependency>> ModDeps;
    std::vector<std::string> OwnedStrings;

    void Reset() {
        OwnerId = "test.runtime";
        OwnerHandle = 42;
        LogDir = "/tmp/bml-test";
        ResourceText = std::string("alpha\0beta", 10);
        ForceReadResourceError = false;
        Logs.clear();
        Mods.clear();
        ModDefs.clear();
        ModDeps.clear();
        OwnedStrings.clear();
    }
};

MockHostState g_Host;

#if BML_HAS_STD_FORMAT
struct ThrowingFormatterValue {};
#endif

const BML_ModContextInterface g_HostContextApi{
    BML_IFACE_HEADER(BML_ModContextInterface, BML_MOD_CONTEXT_INTERFACE_ID, 1, 0),
    // GetOwner
    BML::Detail::Cdecl<[](BML_ModContextHandle handle, BML_ModHandle *outMod) -> int {
        if (!outMod)
            return BML_ERROR_INVALID_PARAMETER;
        if (handle == 0)
            return BML_ERROR_INVALID_HANDLE;
        *outMod = g_Host.OwnerHandle;
        return BML_OK;
    }>::Call,
    // ReadMod
    BML::Detail::Cdecl<[](BML_ModContextHandle handle, BML_ModHandle mod, BML_ModVisitor visitor,
                          void *userData) -> int {
        if (handle == 0)
            return BML_ERROR_INVALID_HANDLE;
        if (mod == g_Host.OwnerHandle) {
            if (!visitor)
                return BML_OK;
            BML_ModDefinition def{};
            def.StructSize = sizeof(def);
            def.Id = g_Host.OwnerId.c_str();
            def.Name = "Runtime Test Mod";
            def.Version = "1.2.3";
            def.Author = "BML";
            def.Description = "Mock";
            def.MinimumLoaderVersion = "0.4.0";
            if (!g_Host.ModDeps.empty()) {
                def.Dependencies = g_Host.ModDeps.front().data();
                def.DependencyCount = g_Host.ModDeps.front().size();
                def.DependencyStride = sizeof(BML_ModDependency);
            }
            BML_ModInfo info{};
            info.StructSize = sizeof(info);
            info.Handle = mod;
            info.Kind = BML_MOD_KIND_NATIVE;
            info.State = BML_MOD_STATE_LOADED;
            info.Definition = &def;
            info.Diagnostic = "";
            return visitor(userData, &info);
        }
        for (const auto &info : g_Host.Mods) {
            if (info.Handle == mod)
                return visitor ? visitor(userData, &info) : BML_OK;
        }
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    // FindMod
    BML::Detail::Cdecl<[](BML_ModContextHandle handle, const char *id, BML_ModHandle *outMod) -> int {
        if (!id || !outMod)
            return BML_ERROR_INVALID_PARAMETER;
        if (handle == 0)
            return BML_ERROR_INVALID_HANDLE;
        if (g_Host.OwnerId == id) {
            *outMod = g_Host.OwnerHandle;
            return BML_OK;
        }
        for (const auto &info : g_Host.Mods) {
            if (info.Definition && info.Definition->Id && std::strcmp(info.Definition->Id, id) == 0) {
                *outMod = info.Handle;
                return BML_OK;
            }
        }
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    // VisitMods
    BML::Detail::Cdecl<[](BML_ModContextHandle handle, BML_ModVisitor visitor, void *userData) -> int {
        if (handle == 0)
            return BML_ERROR_INVALID_HANDLE;
        if (!visitor)
            return BML_ERROR_INVALID_PARAMETER;
        for (const auto &info : g_Host.Mods) {
            const int code = visitor(userData, &info);
            if (code != BML_OK)
                return code;
        }
        return BML_OK;
    }>::Call,
    // Log
    BML::Detail::Cdecl<[](BML_ModContextHandle handle, uint32_t level, const char *message,
                          size_t length) -> int {
        if (handle == 0)
            return BML_ERROR_INVALID_HANDLE;
        if (!message && length > 0)
            return BML_ERROR_INVALID_PARAMETER;
        g_Host.Logs.emplace_back(level, std::string(message ? message : "", length));
        return BML_OK;
    }>::Call,
    // GetDirectory
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, char *buffer, size_t capacity,
                          size_t *required) -> int {
        const size_t needed = g_Host.LogDir.size() + 1;
        if (required)
            *required = needed;
        if (!buffer || capacity < needed)
            return BML_ERROR_BUFFER_TOO_SMALL;
        std::memcpy(buffer, g_Host.LogDir.c_str(), needed);
        return BML_OK;
    }>::Call,
    // GetResourcePath
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *rel, char *buffer, size_t capacity,
                          size_t *required) -> int {
        if (!rel)
            return BML_ERROR_INVALID_PARAMETER;
        const std::string full = g_Host.LogDir + "/" + rel;
        const size_t needed = full.size() + 1;
        if (required)
            *required = needed;
        if (!buffer || capacity < needed)
            return BML_ERROR_BUFFER_TOO_SMALL;
        std::memcpy(buffer, full.c_str(), needed);
        return BML_OK;
    }>::Call,
    // ReadResource
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *rel, void *buffer, size_t capacity,
                          size_t *required) -> int {
        if (!rel)
            return BML_ERROR_INVALID_PARAMETER;
        if (g_Host.ForceReadResourceError)
            return BML_ERROR_RESOURCE_PERMISSION;
        const size_t needed = g_Host.ResourceText.size();
        if (required)
            *required = needed;
        if (capacity < needed)
            return BML_ERROR_BUFFER_TOO_SMALL;
        if (needed > 0 && buffer)
            std::memcpy(buffer, g_Host.ResourceText.data(), needed);
        return BML_OK;
    }>::Call,
    // ResourceExists
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *rel, uint32_t *outExists) -> int {
        if (!rel || !outExists)
            return BML_ERROR_INVALID_PARAMETER;
        if (g_Host.ForceReadResourceError)
            return BML_ERROR_RESOURCE_PERMISSION;
        *outExists = std::strcmp(rel, "missing.txt") == 0 ? 0u : 1u;
        return BML_OK;
    }>::Call,
};

struct StubRegistration final : BML::Mod::Detail::ManagedRegistration {
    int NextRetireCode = BML_OK;
    int RetireCalls = 0;
    bool Retired = false;

    int Retire() noexcept override {
        ++RetireCalls;
        if (NextRetireCode == BML_OK)
            Retired = true;
        return NextRetireCode;
    }

    bool IsRetired() const noexcept override { return Retired; }
};

struct MockDataShareHost {
    int RetireCalls = 0;
    int RetireReturnCode = BML_OK;
    int CallbackRuns = 0;
    int CleanupRuns = 0;
};

} // namespace

#if BML_HAS_STD_FORMAT
template <>
struct std::formatter<ThrowingFormatterValue> : std::formatter<std::string_view> {
    template <class FormatContext>
    auto format(const ThrowingFormatterValue &, FormatContext &ctx) const {
        throw std::runtime_error("formatter blew up");
        return std::formatter<std::string_view>::format("never", ctx);
    }
};
#endif

int BML_CDECL BML_GetInterface(const char *id, uint16_t major, const void **out) {
    *out = nullptr;
    if (std::strcmp(id, BML_MOD_CONTEXT_INTERFACE_ID) != 0)
        return BML_ERROR_NOT_FOUND;
    if (major != 1)
        return BML_ERROR_VERSION_MISMATCH;
    *out = &g_HostContextApi;
    return BML_OK;
}

TEST(ModRuntime, SlotDestructionRetiresBeforeDestroyingInstanceAndPreservesResultError) {
    g_Host.Reset();
    static std::vector<std::string> order;
    order.clear();

    struct ProbeReg final : BML::Mod::Detail::ManagedRegistration {
        std::vector<std::string> *Log = nullptr;
        bool Done = false;
        int Retire() noexcept override {
            Log->push_back("retire");
            Done = true;
            return BML_OK;
        }
        bool IsRetired() const noexcept override { return Done; }
    };

    struct TestMod final : BML::Mod::Instance {
        ~TestMod() noexcept override { order.push_back("dtor"); }

        void OnLoad(const BML::Context &ctx) override {
            if (ctx.Mods().Id() == "throw-not-found")
                throw BML::ResultError(BML_ERROR_NOT_FOUND, "missing config");
            if (ctx.Mods().Id() == "throw-ok")
                throw BML::ResultError(BML_OK, "normalized ok");
        }

        void OnUnload(const BML::Context &) override { order.push_back("unload"); }
    };

    void *instance = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<TestMod>::CreateWithOwner(101, "throw-not-found", &instance),
              BML_OK);
    EXPECT_EQ(BML::Mod::Detail::Export<TestMod>::OnLoad(instance, 101), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(BML::Mod::Detail::Export<TestMod>::OnUnload(instance, 101), BML_OK);
    BML::Mod::Detail::Export<TestMod>::Destroy(instance);
    order.clear();

    // Throwing ResultError(BML_OK) must normalize to BML_ERROR_FAIL across ABI exit.
    ASSERT_EQ(BML::Mod::Detail::Export<TestMod>::CreateWithOwner(102, "throw-ok", &instance),
              BML_OK);
    EXPECT_EQ(BML::Mod::Detail::Export<TestMod>::OnLoad(instance, 102), BML_ERROR_FAIL);
    EXPECT_EQ(BML::Mod::Detail::Export<TestMod>::OnUnload(instance, 102), BML_OK);
    BML::Mod::Detail::Export<TestMod>::Destroy(instance);
    order.clear();

    // Normal slot verifies RetireAll completes before ~TestMod runs.
    ASSERT_EQ(BML::Mod::Detail::Export<TestMod>::CreateWithOwner(103, "normal", &instance),
              BML_OK);
    auto *slot = static_cast<BML::Mod::Detail::ModSlot<TestMod> *>(instance);
    auto reg = std::make_shared<ProbeReg>();
    reg->Log = &order;
    uint64_t regId = 0;
    uint64_t regGen = 0;
    ASSERT_EQ(slot->Base.Owned.Reserve(reg, regId, regGen), BML_OK);
    EXPECT_EQ(BML::Mod::Detail::Export<TestMod>::OnLoad(instance, 103), BML_OK);
    EXPECT_EQ(BML::Mod::Detail::Export<TestMod>::OnUnload(instance, 103), BML_OK);
    BML::Mod::Detail::Export<TestMod>::Destroy(instance);

    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], "unload");
    EXPECT_EQ(order[1], "retire");
    EXPECT_EQ(order[2], "dtor");
}

TEST(ModRuntime, TwoStateOnUnloadRetriesRemainingRetirementWithoutReRunningUserUnload) {
    g_Host.Reset();
    static int userUnloadCalls = 0;
    static int dtors = 0;
    static bool throwInUnload = false;
    userUnloadCalls = 0;
    dtors = 0;
    throwInUnload = false;

    struct StatefulMod final : BML::Mod::Instance {
        ~StatefulMod() noexcept override { ++dtors; }
        void OnUnload(const BML::Context &ctx) override {
            ++userUnloadCalls;
            // Registering during Retiring must fail with BML_ERROR_FROZEN.
            auto frozen = ctx.Events().OnStartLevel([] {});
            EXPECT_FALSE(frozen);
            EXPECT_EQ(frozen.Code(), BML_ERROR_FROZEN);
            if (throwInUnload)
                throw BML::ResultError(BML_ERROR_BUSY, "user unload failed");
        }
    };

    void *instance = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<StatefulMod>::CreateWithOwner(201, "retry.mod", &instance),
              BML_OK);
    auto *slot = static_cast<BML::Mod::Detail::ModSlot<StatefulMod> *>(instance);
    auto reg = std::make_shared<StubRegistration>();
    reg->NextRetireCode = BML_ERROR_BUSY;
    uint64_t id = 0, gen = 0;
    ASSERT_EQ(slot->Base.Owned.Reserve(reg, id, gen), BML_OK);

    // Round 1: User OnUnload succeeds cleanly, RetireAll fails with BUSY.
    EXPECT_EQ(BML::Mod::Detail::Export<StatefulMod>::OnUnload(instance, 201), BML_ERROR_BUSY);
    EXPECT_EQ(userUnloadCalls, 1);
    EXPECT_EQ(reg->RetireCalls, 1);
    EXPECT_TRUE(slot->Base.UserUnloadSucceeded);
    EXPECT_FALSE(slot->Base.RetirementComplete);
    EXPECT_FALSE(slot->Base.CanDestroy());
    EXPECT_EQ(dtors, 0);

    // Round 2: Retry must NOT re-run user OnUnload, only retry remaining retirement.
    reg->NextRetireCode = BML_OK;
    EXPECT_EQ(BML::Mod::Detail::Export<StatefulMod>::OnUnload(instance, 201), BML_OK);
    EXPECT_EQ(userUnloadCalls, 1);
    EXPECT_EQ(reg->RetireCalls, 2);
    EXPECT_TRUE(slot->Base.RetirementComplete);
    EXPECT_TRUE(slot->Base.CanDestroy());
    BML::Mod::Detail::Export<StatefulMod>::Destroy(instance);
    EXPECT_EQ(dtors, 1);

    // Throwing user OnUnload still executes RetireAll unconditionally.
    userUnloadCalls = 0;
    dtors = 0;
    throwInUnload = true;
    ASSERT_EQ(BML::Mod::Detail::Export<StatefulMod>::CreateWithOwner(202, "throw.mod", &instance),
              BML_OK);
    slot = static_cast<BML::Mod::Detail::ModSlot<StatefulMod> *>(instance);
    auto reg2 = std::make_shared<StubRegistration>();
    ASSERT_EQ(slot->Base.Owned.Reserve(reg2, id, gen), BML_OK);
    EXPECT_EQ(BML::Mod::Detail::Export<StatefulMod>::OnUnload(instance, 202), BML_ERROR_BUSY);
    EXPECT_EQ(reg2->RetireCalls, 1);
    EXPECT_FALSE(slot->Base.UserUnloadSucceeded);
    EXPECT_TRUE(slot->Base.RetirementComplete);
    BML::Mod::Detail::Export<StatefulMod>::Destroy(instance);
    EXPECT_EQ(dtors, 1);
}

TEST(ModRuntime, DuplicateLiveKeyRejectedAndMultiInstanceHandlesStayIsolated) {
    g_Host.Reset();
    struct MultiMod final : BML::Mod::Instance {
        int Hits = 0;
        BML::EventHandle Handle;

        void OnLoad(const BML::Context &ctx) override {
            auto sub = ctx.Events().OnStartLevel([this] { ++Hits; });
            ASSERT_TRUE(sub);
            Handle = std::move(sub).Value();
        }
    };

    void *inst1 = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<MultiMod>::CreateWithOwner(301, "mod.one", &inst1), BML_OK);
    void *dup = reinterpret_cast<void *>(1);
    EXPECT_EQ(BML::Mod::Detail::Export<MultiMod>::CreateWithOwner(301, "mod.dup", &dup),
              BML_ERROR_ALREADY_EXISTS);
    EXPECT_EQ(dup, nullptr);

    void *inst2 = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<MultiMod>::CreateWithOwner(302, "mod.two", &inst2), BML_OK);

    EXPECT_EQ(BML::Mod::Detail::Export<MultiMod>::OnLoad(inst1, 301), BML_OK);
    EXPECT_EQ(BML::Mod::Detail::Export<MultiMod>::OnLoad(inst2, 302), BML_OK);

    auto *s1 = static_cast<BML::Mod::Detail::ModSlot<MultiMod> *>(inst1);
    auto *s2 = static_cast<BML::Mod::Detail::ModSlot<MultiMod> *>(inst2);

    // Worker thread must fail with WRONG_THREAD before touching slot state.
    int workerCancelCode = BML_OK;
    int workerSubCode = BML_OK;
    std::thread worker([&] {
        auto hCopy = s1->ModInstance.Handle;
        workerCancelCode = hCopy.Cancel().Code();
        auto sub = BML::Mod::Detail::ContextAccess::Make(301, s1->Base.Generation)
                       .Events()
                       .OnStartLevel([] {});
        workerSubCode = sub.Code();
    });
    worker.join();
    EXPECT_EQ(workerCancelCode, BML_ERROR_WRONG_THREAD);
    EXPECT_EQ(workerSubCode, BML_ERROR_WRONG_THREAD);

    // Events fire only on the target instance.
    EXPECT_EQ(BML::Mod::Detail::Export<MultiMod>::OnGameEvent(inst1, 301, BML_GAME_EVENT_START_LEVEL),
              BML_OK);
    EXPECT_EQ(s1->ModInstance.Hits, 1);
    EXPECT_EQ(s2->ModInstance.Hits, 0);

    // Destroying inst1 invalidates old Handle even when handle 301 is later reused.
    BML::EventHandle staleHandle = s1->ModInstance.Handle;
    EXPECT_TRUE(staleHandle.IsValid());
    EXPECT_EQ(BML::Mod::Detail::Export<MultiMod>::OnUnload(inst1, 301), BML_OK);
    BML::Mod::Detail::Export<MultiMod>::Destroy(inst1);

    EXPECT_FALSE(staleHandle.IsValid());
    EXPECT_EQ(staleHandle.Cancel().Code(), BML_ERROR_INVALID_HANDLE);

    void *inst1Reborn = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<MultiMod>::CreateWithOwner(301, "mod.one", &inst1Reborn),
              BML_OK);
    EXPECT_EQ(BML::Mod::Detail::Export<MultiMod>::OnLoad(inst1Reborn, 301), BML_OK);
    EXPECT_FALSE(staleHandle.IsValid());
    EXPECT_EQ(staleHandle.Cancel().Code(), BML_ERROR_INVALID_HANDLE);

    EXPECT_EQ(BML::Mod::Detail::Export<MultiMod>::OnUnload(inst1Reborn, 301), BML_OK);
    BML::Mod::Detail::Export<MultiMod>::Destroy(inst1Reborn);
    EXPECT_EQ(BML::Mod::Detail::Export<MultiMod>::OnUnload(inst2, 302), BML_OK);
    BML::Mod::Detail::Export<MultiMod>::Destroy(inst2);
}

TEST(ModRuntime, SlotLessContextSupportsQueriesAndRejectsNativeSubscriptions) {
    g_Host.Reset();
    const BML::Context ctx = BML::Mod::Detail::ContextAccess::Make(777);

    // Stateless services work without a native ModSlot.
    ctx.Log().Info("slot-less info");
    ASSERT_EQ(g_Host.Logs.size(), 1u);
    EXPECT_EQ(g_Host.Logs[0].second, "slot-less info");
    EXPECT_TRUE(ctx.Mods().Id().empty());
    auto id = ctx.Mods().TryId();
    ASSERT_TRUE(id);
    EXPECT_EQ(id.Value(), "test.runtime");

    auto text = ctx.Resources().ReadText("file.txt");
    ASSERT_TRUE(text);
    EXPECT_EQ(text.Value().size(), 10u);
    EXPECT_EQ(text.Value()[5], '\0');

    // Managed native EventBus rejects slot-less Context cleanly instead of fabricating a global slot.
    auto sub = ctx.Events().OnStartLevel([] {});
    EXPECT_FALSE(sub);
    EXPECT_EQ(sub.Code(), BML_ERROR_UNAVAILABLE);
}

TEST(ModRuntime, EventBusReallocSelfCancelNestedDispatchExceptionAndReclaim) {
    g_Host.Reset();
    struct BusMod final : BML::Mod::Instance {
        std::vector<BML::EventHandle> Handles;
        std::vector<int> Trace;
        bool ThrowNext = false;
        BML::Context CtxCopy;
        void *SelfInstance = nullptr;
        BML::EventHandle SelfCancel;
        BML::EventHandle TargetB;
    };

    void *instance = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<BusMod>::CreateWithOwner(401, "bus.mod", &instance), BML_OK);
    auto *slot = static_cast<BML::Mod::Detail::ModSlot<BusMod> *>(instance);
    auto &mod = slot->ModInstance;
    mod.SelfInstance = instance;
    mod.CtxCopy = BML::Mod::Detail::ContextAccess::Make(401, slot->Base.Generation);

    auto hA = mod.CtxCopy.Events().OnStartLevel([&] {
        mod.Trace.push_back(1);
        // Cancel self and unexecuted B; force vector growth by adding many listeners; trigger nested!
        EXPECT_TRUE(mod.SelfCancel.Cancel());
        EXPECT_TRUE(mod.TargetB.Cancel());
        for (int i = 0; i < 64; ++i) {
            auto added = mod.CtxCopy.Events().OnStartLevel([&, i] { mod.Trace.push_back(100 + i); });
            ASSERT_TRUE(added);
            mod.Handles.push_back(std::move(added).Value());
        }
        // Nested dispatch sees newly added listeners while outer loop skips B and stops at limit.
        EXPECT_EQ(BML::Mod::Detail::Export<BusMod>::OnGameEvent(mod.SelfInstance, 401,
                                                                BML_GAME_EVENT_START_LEVEL),
                  BML_OK);
        if (mod.ThrowNext)
            throw BML::ResultError(BML_ERROR_NOT_FOUND, "listener aborted");
    });
    ASSERT_TRUE(hA);
    mod.SelfCancel = std::move(hA).Value();

    auto hB = mod.CtxCopy.Events().OnStartLevel([&] { mod.Trace.push_back(2); });
    ASSERT_TRUE(hB);
    mod.TargetB = std::move(hB).Value();

    // Also verify OnAnyGameEvent & Pre/Post command phase filtering.
    std::vector<BML::GameEvent> anySeen;
    std::vector<uint32_t> cmdPhases;
    auto hAny = mod.CtxCopy.Events().OnAnyGameEvent(
        [&](const BML::Context &, BML::GameEvent ev) { anySeen.push_back(ev); });
    auto hPre = mod.CtxCopy.Events().OnPreCommand(
        [&](const BML::Context &, const BML::Mod::CommandEvent &ev) { cmdPhases.push_back(ev.Phase); });
    auto hPost = mod.CtxCopy.Events().OnPostCommand(
        [&](const BML::Context &, const BML::Mod::CommandEvent &ev) {
            cmdPhases.push_back(10u + ev.Phase);
        });
    ASSERT_TRUE(hAny && hPre && hPost);

    EXPECT_EQ(BML::Mod::Detail::Export<BusMod>::OnGameEvent(instance, 401, BML_GAME_EVENT_START_LEVEL),
              BML_OK);
    // Outer trace: 1 (A), nested ran 100..163, B(2) was skipped cleanly!
    ASSERT_FALSE(mod.Trace.empty());
    EXPECT_EQ(mod.Trace.front(), 1);
    EXPECT_EQ(std::find(mod.Trace.begin(), mod.Trace.end(), 2), mod.Trace.end());
    EXPECT_EQ(mod.Trace.size(), 65u);
    EXPECT_EQ(anySeen.size(), 2u); // nested + outer

    // Verify exception inside listener preserves error code and restores DispatchDepth cleanly.
    mod.Trace.clear();
    bool throwFirstPause = true;
    auto hThrow = mod.CtxCopy.Events().OnPauseLevel([&] {
        // Trigger growth and throw ResultError on first invocation.
        if (throwFirstPause) {
            throwFirstPause = false;
            for (int i = 0; i < 16; ++i)
                (void)mod.CtxCopy.Events().OnPauseLevel([&] { mod.Trace.push_back(9); });
            throw BML::ResultError(BML_ERROR_NOT_FOUND, "boom");
        }
    });
    ASSERT_TRUE(hThrow);
    EXPECT_EQ(BML::Mod::Detail::Export<BusMod>::OnGameEvent(instance, 401, BML_GAME_EVENT_PAUSE_LEVEL),
              BML_ERROR_NOT_FOUND);
    EXPECT_EQ(mod.Trace.size(), 0u);
    EXPECT_EQ(BML::Mod::Detail::Export<BusMod>::OnGameEvent(instance, 401, BML_GAME_EVENT_PAUSE_LEVEL),
              BML_OK);
    EXPECT_EQ(mod.Trace.size(), 16u); // newly added ran on second dispatch; DispatchDepth stayed balanced!

    // Command phases
    const char *args[] = {"arg"};
    BML_CommandEvent cmdPre{sizeof(BML_CommandEvent), BML_COMMAND_EVENT_PRE, "cmd", "cmd", args, 1, 0};
    BML_CommandEvent cmdPost{sizeof(BML_CommandEvent), BML_COMMAND_EVENT_POST, "cmd", "cmd", args, 1, 0};
    EXPECT_EQ(BML::Mod::Detail::Export<BusMod>::OnCommandEvent(instance, 401, &cmdPre), BML_OK);
    EXPECT_EQ(BML::Mod::Detail::Export<BusMod>::OnCommandEvent(instance, 401, &cmdPost), BML_OK);
    ASSERT_EQ(cmdPhases.size(), 2u);
    EXPECT_EQ(cmdPhases[0], BML_COMMAND_EVENT_PRE);
    EXPECT_EQ(cmdPhases[1], 10u + BML_COMMAND_EVENT_POST);

    // Verify Scoped<EventHandle> cancels on destruction.
    {
        auto res = mod.CtxCopy.Events().OnDead([&] { mod.Trace.push_back(77); });
        ASSERT_TRUE(res);
        BML::Scoped<BML::EventHandle> scoped(std::move(res).Value());
        EXPECT_TRUE(scoped->IsValid());
    }
    EXPECT_EQ(BML::Mod::Detail::Export<BusMod>::OnGameEvent(instance, 401, BML_GAME_EVENT_DEAD),
              BML_OK);
    EXPECT_EQ(std::find(mod.Trace.begin(), mod.Trace.end(), 77), mod.Trace.end());

    EXPECT_EQ(BML::Mod::Detail::Export<BusMod>::OnUnload(instance, 401), BML_OK);
    BML::Mod::Detail::Export<BusMod>::Destroy(instance);
}

TEST(ModRuntime, DataShareRequestControlCoversAllFourPaths) {
    using Control = BML::Mod::Detail::DataShareRequestControl;
    BML::Mod::Detail::OwnedRegistry registry;

    // 1. Synchronous immediate completion before RequestForOwner returns 0.
    {
        int cbRuns = 0, cleanRuns = 0;
        auto ctrl = std::make_shared<Control>(
            [&](const char *k, const void *, size_t sz) {
                ++cbRuns;
                EXPECT_STREQ(k, "k1");
                EXPECT_EQ(sz, 0u);
            },
            [](BML_DataShareRequest) { return BML_OK; });
        uint64_t id = 0, gen = 0;
        ASSERT_EQ(registry.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&registry, id);
        ctrl->ArmSelfHostReference();

        ctrl->OnCallback("k1", nullptr, 0);
        ctrl->OnCleanup();
        ++cleanRuns;
        EXPECT_EQ(ctrl->FinalizeSubmit(0), Control::SubmitOutcome::AlreadyCompleted);
        EXPECT_EQ(cbRuns, 1);
        EXPECT_EQ(cleanRuns, 1);
        EXPECT_TRUE(registry.Empty());
    }

    // 2a. Rejected WITH cleanup only.
    {
        auto ctrl = std::make_shared<Control>(
            [](const char *, const void *, size_t) { FAIL() << "Callback must not run"; },
            [](BML_DataShareRequest) { return BML_OK; });
        uint64_t id = 0, gen = 0;
        ASSERT_EQ(registry.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&registry, id);
        ctrl->ArmSelfHostReference();

        ctrl->OnCleanup();
        EXPECT_EQ(ctrl->FinalizeSubmit(0), Control::SubmitOutcome::Rejected);
        EXPECT_TRUE(ctrl->CleanupSeen());
        EXPECT_FALSE(ctrl->CallbackSeen());
        EXPECT_TRUE(registry.Empty());
    }

    // 2b. Rejected WITHOUT cleanup (cleanup pointer validation failure): no leak/double-free.
    {
        auto destroyed = std::make_shared<bool>(false);
        {
            std::weak_ptr<Control> weak;
            {
                auto ctrl = std::make_shared<Control>(
                    [destroyed](const char *, const void *, size_t) {},
                    [](BML_DataShareRequest) { return BML_OK; });
                weak = ctrl;
                uint64_t id = 0, gen = 0;
                ASSERT_EQ(registry.Reserve(ctrl, id, gen), BML_OK);
                ctrl->BindReservation(&registry, id);
                ctrl->ArmSelfHostReference();
                EXPECT_EQ(ctrl->FinalizeSubmit(0), Control::SubmitOutcome::Rejected);
            }
            EXPECT_TRUE(weak.expired());
        }
        EXPECT_TRUE(registry.Empty());
    }

    // 3. Concurrent writer finishes BEFORE non-zero request is written back: must stay Retired.
    {
        int cbRuns = 0;
        auto ctrl = std::make_shared<Control>(
            [&](const char *, const void *, size_t) { ++cbRuns; },
            [](BML_DataShareRequest) {
                ADD_FAILURE() << "Retire must not cancel an already-completed request";
                return BML_OK;
            });
        uint64_t id = 0, gen = 0;
        ASSERT_EQ(registry.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&registry, id);
        ctrl->ArmSelfHostReference();

        ctrl->OnCallback("k3", nullptr, 0);
        ctrl->OnCleanup();
        EXPECT_EQ(ctrl->FinalizeSubmit(77), Control::SubmitOutcome::Queued);
        EXPECT_TRUE(ctrl->IsRetired());
        EXPECT_EQ(registry.RetireAll(), BML_OK);
        EXPECT_EQ(cbRuns, 1);
    }

    // 4. Normal queued request retired by OwnedRegistry.
    {
        BML_DataShareRequest cancelledReq = 0;
        auto ctrl = std::make_shared<Control>(
            [](const char *, const void *, size_t) {},
            [&](BML_DataShareRequest r) {
                cancelledReq = r;
                return BML_OK;
            });
        BML::Mod::Detail::OwnedRegistry liveRegistry;
        uint64_t id = 0, gen = 0;
        ASSERT_EQ(liveRegistry.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&liveRegistry, id);
        ctrl->ArmSelfHostReference();
        EXPECT_EQ(ctrl->FinalizeSubmit(99), Control::SubmitOutcome::Queued);
        EXPECT_FALSE(ctrl->IsRetired());
        EXPECT_EQ(liveRegistry.RetireAll(), BML_OK);
        EXPECT_EQ(cancelledReq, 99u);
        ctrl->OnCleanup();
        EXPECT_TRUE(liveRegistry.Empty());
    }
}

TEST(ModRuntime, LogModsAndResourcesContracts) {
    g_Host.Reset();

    BML_ModDependency reqDep{sizeof(BML_ModDependency), "dep.req", "1.2.0", 0};
    g_Host.ModDeps.push_back({reqDep});

    g_Host.ModDefs.resize(2);
    g_Host.ModDefs[0] = {sizeof(BML_ModDefinition), "dep.req", "Dep", "1.3.0-alpha.2+meta",
                         "BML", "", "", nullptr, 0, sizeof(BML_ModDependency)};
    g_Host.ModDefs[1] = {sizeof(BML_ModDefinition), "other.mod", "Other", "2.0.0",
                         "BML", "", "", nullptr, 0, sizeof(BML_ModDependency)};
    g_Host.Mods.resize(2);
    g_Host.Mods[0] = {sizeof(BML_ModInfo), 1001, BML_MOD_KIND_NATIVE, BML_MOD_STATE_LOADED,
                      &g_Host.ModDefs[0], ""};
    g_Host.Mods[1] = {sizeof(BML_ModInfo), 1002, BML_MOD_KIND_SCRIPT, BML_MOD_STATE_LOADED,
                      &g_Host.ModDefs[1], ""};

    struct ServiceMod final : BML::Mod::Instance {};
    void *instance = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<ServiceMod>::CreateWithOwner(501, "test.runtime", &instance),
              BML_OK);
    auto *slot = static_cast<BML::Mod::Detail::ModSlot<ServiceMod> *>(instance);
    const BML::Context ctx = BML::Mod::Detail::ContextAccess::Make(501, slot->Base.Generation);

    EXPECT_EQ(ctx.Mods().Id(), "test.runtime");
    auto list = ctx.Mods().List();
    ASSERT_TRUE(list);
    EXPECT_EQ(list.Value().size(), 2u);
    EXPECT_TRUE(ctx.Mods().IsValidVersion("1.2.3-beta.1+build.9"));
    EXPECT_FALSE(ctx.Mods().IsValidVersion("01.2.3"));
    EXPECT_TRUE(ctx.Mods().MeetsVersion("1.3.0+build.1", "1.3.0"));
    EXPECT_EQ(*ctx.Mods().CompareVersion("1.0.0-alpha", "1.0.0"), std::strong_ordering::less);
    auto depsOk = ctx.Mods().CheckDependencies();
    ASSERT_TRUE(depsOk);
    EXPECT_TRUE(depsOk.Value()); // 1.3.0-alpha.2 > 1.2.0 -> satisfied
    g_Host.ModDeps[0][0].MinimumVersion = "1.3.0";
    depsOk = ctx.Mods().CheckDependencies();
    ASSERT_TRUE(depsOk);
    EXPECT_FALSE(depsOk.Value()); // 1.3.0-alpha.2 < 1.3.0 -> not satisfied

    // Resources
    EXPECT_TRUE(ctx.Resources().Exists("ok.txt"));
    EXPECT_FALSE(ctx.Resources().Exists("missing.txt"));
    g_Host.ResourceText.clear();
    auto emptyText = ctx.Resources().ReadText("empty.txt");
    ASSERT_TRUE(emptyText);
    EXPECT_TRUE(emptyText.Value().empty());

    g_Host.ForceReadResourceError = true;
    auto errText = ctx.Resources().ReadText("missing.txt");
    EXPECT_FALSE(errText);
    EXPECT_EQ(errText.Code(), BML_ERROR_RESOURCE_PERMISSION);
    auto tryEx = ctx.Resources().TryExists("missing.txt");
    EXPECT_FALSE(tryEx);
    EXPECT_EQ(tryEx.Code(), BML_ERROR_RESOURCE_PERMISSION);

    // Log (always available unformatted + conditional formatted fallback)
    ctx.Log().Info("plain line");
    ctx.Log().Warn("warn line");
    ctx.Log().Error("error line");
#if BML_HAS_STD_FORMAT
    ctx.Log().Info("fmt {}", 42);
    ctx.Log().Error("bad {}", ThrowingFormatterValue{});
    ASSERT_EQ(g_Host.Logs.size(), 5u);
    EXPECT_EQ(g_Host.Logs[3].second, "fmt 42");
    EXPECT_EQ(g_Host.Logs[4].second, "[format error]");
#else
    ASSERT_EQ(g_Host.Logs.size(), 3u);
#endif

    EXPECT_EQ(BML::Mod::Detail::Export<ServiceMod>::OnUnload(instance, 501), BML_OK);
    BML::Mod::Detail::Export<ServiceMod>::Destroy(instance);
}
