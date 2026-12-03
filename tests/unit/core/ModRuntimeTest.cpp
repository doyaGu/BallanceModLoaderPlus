#include "ModRuntimeTestPeerTu.h"

#include "BML/Mod.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

struct MockEventEntry {
    enum class Family { Game, Cheat, LoadObject, LoadScript, Command, Config, Physicalize, Unphysicalize };
    BML_EventHandle Handle = 0;
    uint64_t Seq = 0;
    BML_ModContextHandle Context = 0;
    Family Kind = Family::Game;
    uint32_t FilterCode = 0;
    std::string FilterCategory;
    std::string FilterKey;
    BML_GameEventCallback GameCb = nullptr;
    BML_CheatEventCallback CheatCb = nullptr;
    BML_LoadObjectEventCallback LoadObjCb = nullptr;
    BML_LoadScriptEventCallback LoadScriptCb = nullptr;
    BML_CommandEventCallback CmdCb = nullptr;
    BML_ConfigEventCallback CfgCb = nullptr;
    BML_PhysicalizeEventCallback PhysCb = nullptr;
    BML_ObjectEventCallback UnphysCb = nullptr;
    void *UserData = nullptr;
    BML_EventReleaseCallback Release = nullptr;
    bool Canceled = false;
    uint32_t InFlight = 0;
};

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
    BML_EventHandle NextEventHandle = 1;
    uint64_t NextEventSeq = 1;
    std::vector<std::shared_ptr<MockEventEntry>> EventEntries;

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
        auto leftover = std::move(EventEntries);
        EventEntries.clear();
        for (const auto &entry : leftover) {
            if (entry && entry->Release)
                entry->Release(entry->UserData);
        }
        NextEventHandle = 1;
        NextEventSeq = 1;
    }

    int UnsubscribeEvent(BML_ModContextHandle ctx, BML_EventHandle handle) {
        std::shared_ptr<MockEventEntry> releaseNow;
        for (auto it = EventEntries.begin(); it != EventEntries.end(); ++it) {
            if ((*it)->Handle == handle) {
                if ((*it)->Context != ctx)
                    return BML_ERROR_ACCESS_DENIED;
                if ((*it)->Canceled)
                    return BML_ERROR_INVALID_HANDLE;
                (*it)->Canceled = true;
                if ((*it)->InFlight == 0) {
                    releaseNow = std::move(*it);
                    EventEntries.erase(it);
                }
                break;
            }
        }
        if (releaseNow) {
            if (releaseNow->Release)
                releaseNow->Release(releaseNow->UserData);
            return BML_OK;
        }
        for (const auto &entry : EventEntries) {
            if (entry->Handle == handle && entry->Canceled)
                return BML_OK;
        }
        return BML_ERROR_INVALID_HANDLE;
    }

    void ReleaseCanceledIdle(const std::shared_ptr<MockEventEntry> &entry) {
        if (!entry || !entry->Canceled || entry->InFlight != 0)
            return;
        auto it = std::find(EventEntries.begin(), EventEntries.end(), entry);
        if (it != EventEntries.end()) {
            auto removed = std::move(*it);
            EventEntries.erase(it);
            if (removed->Release)
                removed->Release(removed->UserData);
        }
    }

    template <class InvokeFn>
    int DispatchEvents(BML_ModContextHandle ctx, MockEventEntry::Family kind, InvokeFn &&invoke) {
        const uint64_t seqLimit = NextEventSeq;
        std::vector<std::shared_ptr<MockEventEntry>> snapshot;
        for (const auto &entry : EventEntries) {
            if (entry && entry->Context == ctx && entry->Kind == kind && !entry->Canceled &&
                entry->Seq < seqLimit) {
                snapshot.push_back(entry);
            }
        }
        for (const auto &entry : snapshot) {
            if (entry->Canceled)
                continue;
            ++entry->InFlight;
            const int rc = invoke(*entry);
            --entry->InFlight;
            if (entry->Canceled && entry->InFlight == 0)
                ReleaseCanceledIdle(entry);
            if (rc != BML_OK)
                return rc;
        }
        return BML_OK;
    }

    int DispatchGame(BML_ModContextHandle ctx, BML_GameEvent ev) {
        const BML_GameEventPayload payload{sizeof(payload), ev};
        return DispatchEvents(ctx, MockEventEntry::Family::Game, [&](const MockEventEntry &e) {
            if (e.FilterCode != BML_GAME_EVENT_ANY && e.FilterCode != ev)
                return BML_OK;
            return e.GameCb(e.UserData, ctx, &payload);
        });
    }

    int DispatchCheat(BML_ModContextHandle ctx, const BML_CheatEvent *ev) {
        return DispatchEvents(ctx, MockEventEntry::Family::Cheat, [&](const MockEventEntry &e) {
            return e.CheatCb(e.UserData, ctx, ev);
        });
    }

    int DispatchLoadObject(BML_ModContextHandle ctx, const BML_LoadObjectEvent *ev) {
        return DispatchEvents(ctx, MockEventEntry::Family::LoadObject,
                              [&](const MockEventEntry &e) {
                                  return e.LoadObjCb(e.UserData, ctx, ev);
                              });
    }

    int DispatchCommand(BML_ModContextHandle ctx, const BML_CommandEvent *ev) {
        return DispatchEvents(ctx, MockEventEntry::Family::Command, [&](const MockEventEntry &e) {
            if (e.FilterCode != BML_COMMAND_EVENT_PHASE_ANY && e.FilterCode != ev->Phase)
                return BML_OK;
            return e.CmdCb(e.UserData, ctx, ev);
        });
    }
};

MockHostState g_Host;

#if BML_HAS_STD_FORMAT
struct ThrowingFormatterValue {};
#else
template <class Ctx>
concept CanPlainLogInfo = requires(const Ctx &c) {
    c.Log().Info("plain");
};

template <class Ctx>
concept CanFormattedLogInfo = requires(const Ctx &c) {
    c.Log().Info("fmt {}", 1);
};

static_assert(CanPlainLogInfo<BML::Context>);
static_assert(!CanFormattedLogInfo<BML::Context>);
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

struct TestHostRegState {
    uint64_t Handle = 0;
    std::function<void(const char *, const void *, size_t)> Callback;
};

template <class CancelFn>
using TestHostControl = BML::Mod::Detail::HostRegistrationControl<TestHostRegState, CancelFn>;

template <class CancelFn>
void InvokeTestHostCallback(const std::shared_ptr<TestHostControl<CancelFn>> &ctrl,
                            const char *key, const void *data, size_t size) noexcept {
    if (!ctrl)
        return;
    typename TestHostControl<CancelFn>::CallbackScope scope(ctrl);
    if (!scope.Entered())
        return;
    const auto &cb = ctrl->StateRef().Callback;
    if (cb) {
        try {
            cb(key, data, size);
        } catch (...) {
        }
    }
}

const BML_EventInterface g_HostEventApi{
    BML_IFACE_HEADER(BML_EventInterface, BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR,
                     BML_EVENT_INTERFACE_MINOR),
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_GameEventSubscription *sub,
                          BML_EventHandle *out) -> int {
        if (!sub || !out || !sub->Callback)
            return BML_ERROR_INVALID_PARAMETER;
        auto e = std::make_shared<MockEventEntry>();
        e->Handle = g_Host.NextEventHandle++;
        e->Seq = g_Host.NextEventSeq++;
        e->Context = ctx;
        e->Kind = MockEventEntry::Family::Game;
        e->FilterCode = sub->Event;
        e->GameCb = sub->Callback;
        e->UserData = sub->UserData;
        e->Release = sub->Release;
        *out = e->Handle;
        g_Host.EventEntries.push_back(std::move(e));
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_CheatEventSubscription *sub,
                          BML_EventHandle *out) -> int {
        if (!sub || !out || !sub->Callback)
            return BML_ERROR_INVALID_PARAMETER;
        auto e = std::make_shared<MockEventEntry>();
        e->Handle = g_Host.NextEventHandle++;
        e->Seq = g_Host.NextEventSeq++;
        e->Context = ctx;
        e->Kind = MockEventEntry::Family::Cheat;
        e->CheatCb = sub->Callback;
        e->UserData = sub->UserData;
        e->Release = sub->Release;
        *out = e->Handle;
        g_Host.EventEntries.push_back(std::move(e));
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_LoadObjectEventSubscription *sub,
                          BML_EventHandle *out) -> int {
        if (!sub || !out || !sub->Callback)
            return BML_ERROR_INVALID_PARAMETER;
        auto e = std::make_shared<MockEventEntry>();
        e->Handle = g_Host.NextEventHandle++;
        e->Seq = g_Host.NextEventSeq++;
        e->Context = ctx;
        e->Kind = MockEventEntry::Family::LoadObject;
        e->LoadObjCb = sub->Callback;
        e->UserData = sub->UserData;
        e->Release = sub->Release;
        *out = e->Handle;
        g_Host.EventEntries.push_back(std::move(e));
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_LoadScriptEventSubscription *sub,
                          BML_EventHandle *out) -> int {
        if (!sub || !out || !sub->Callback)
            return BML_ERROR_INVALID_PARAMETER;
        auto e = std::make_shared<MockEventEntry>();
        e->Handle = g_Host.NextEventHandle++;
        e->Seq = g_Host.NextEventSeq++;
        e->Context = ctx;
        e->Kind = MockEventEntry::Family::LoadScript;
        e->LoadScriptCb = sub->Callback;
        e->UserData = sub->UserData;
        e->Release = sub->Release;
        *out = e->Handle;
        g_Host.EventEntries.push_back(std::move(e));
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_CommandEventSubscription *sub,
                          BML_EventHandle *out) -> int {
        if (!sub || !out || !sub->Callback)
            return BML_ERROR_INVALID_PARAMETER;
        auto e = std::make_shared<MockEventEntry>();
        e->Handle = g_Host.NextEventHandle++;
        e->Seq = g_Host.NextEventSeq++;
        e->Context = ctx;
        e->Kind = MockEventEntry::Family::Command;
        e->FilterCode = sub->Phase;
        e->CmdCb = sub->Callback;
        e->UserData = sub->UserData;
        e->Release = sub->Release;
        *out = e->Handle;
        g_Host.EventEntries.push_back(std::move(e));
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_ConfigEventSubscription *sub,
                          BML_EventHandle *out) -> int {
        if (!sub || !out || !sub->Callback)
            return BML_ERROR_INVALID_PARAMETER;
        auto e = std::make_shared<MockEventEntry>();
        e->Handle = g_Host.NextEventHandle++;
        e->Seq = g_Host.NextEventSeq++;
        e->Context = ctx;
        e->Kind = MockEventEntry::Family::Config;
        if (sub->Category)
            e->FilterCategory = sub->Category;
        if (sub->Key)
            e->FilterKey = sub->Key;
        e->CfgCb = sub->Callback;
        e->UserData = sub->UserData;
        e->Release = sub->Release;
        *out = e->Handle;
        g_Host.EventEntries.push_back(std::move(e));
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_PhysicalizeEventSubscription *sub,
                          BML_EventHandle *out) -> int {
        if (!sub || !out || !sub->Callback)
            return BML_ERROR_INVALID_PARAMETER;
        auto e = std::make_shared<MockEventEntry>();
        e->Handle = g_Host.NextEventHandle++;
        e->Seq = g_Host.NextEventSeq++;
        e->Context = ctx;
        e->Kind = MockEventEntry::Family::Physicalize;
        e->PhysCb = sub->Callback;
        e->UserData = sub->UserData;
        e->Release = sub->Release;
        *out = e->Handle;
        g_Host.EventEntries.push_back(std::move(e));
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_ObjectEventSubscription *sub,
                          BML_EventHandle *out) -> int {
        if (!sub || !out || !sub->Callback)
            return BML_ERROR_INVALID_PARAMETER;
        auto e = std::make_shared<MockEventEntry>();
        e->Handle = g_Host.NextEventHandle++;
        e->Seq = g_Host.NextEventSeq++;
        e->Context = ctx;
        e->Kind = MockEventEntry::Family::Unphysicalize;
        e->UnphysCb = sub->Callback;
        e->UserData = sub->UserData;
        e->Release = sub->Release;
        *out = e->Handle;
        g_Host.EventEntries.push_back(std::move(e));
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, BML_EventHandle handle) -> int {
        return g_Host.UnsubscribeEvent(ctx, handle);
    }>::Call,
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
    if (std::strcmp(id, BML_MOD_CONTEXT_INTERFACE_ID) == 0) {
        if (major != 1)
            return BML_ERROR_VERSION_MISMATCH;
        *out = &g_HostContextApi;
        return BML_OK;
    }
    if (std::strcmp(id, BML_EVENT_INTERFACE_ID) == 0) {
        if (major != BML_EVENT_INTERFACE_MAJOR)
            return BML_ERROR_VERSION_MISMATCH;
        *out = &g_HostEventApi;
        return BML_OK;
    }
    return BML_ERROR_NOT_FOUND;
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
    EXPECT_EQ(g_Host.DispatchGame(301, BML_GAME_EVENT_START_LEVEL), BML_OK);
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
    struct LiveSevenMod final : BML::Mod::Instance {};
    void *liveSeven = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<LiveSevenMod>::CreateWithOwner(7, "live.mod.seven", &liveSeven),
              BML_OK);

    const BML::Context ctx = BML::Mod::Detail::ContextAccess::Make(7);

    // Stateless services work without a native ModSlot.
    ctx.Log().Info("slot-less info");
    ASSERT_EQ(g_Host.Logs.size(), 1u);
    EXPECT_EQ(g_Host.Logs[0].second, "slot-less info");
    // Slot-less Context (generation == 0) must never borrow a colliding live slot with the same handle.
    EXPECT_TRUE(ctx.Mods().Id().empty());
    auto id = ctx.Mods().TryId();
    ASSERT_TRUE(id);
    EXPECT_EQ(id.Value(), "test.runtime");

    auto text = ctx.Resources().ReadText("file.txt");
    ASSERT_TRUE(text);
    EXPECT_EQ(text.Value().size(), 10u);
    EXPECT_EQ(text.Value()[5], '\0');

    // Managed native EventBus rejects slot-less Context cleanly even when handle 7 has a live slot.
    auto subSameKey = ctx.Events().OnDead([] {});
    EXPECT_FALSE(subSameKey);
    EXPECT_EQ(subSameKey.Code(), BML_ERROR_UNAVAILABLE);

    const BML::Context ctxMissing = BML::Mod::Detail::ContextAccess::Make(777);
    auto subMissing = ctxMissing.Events().OnStartLevel([] {});
    EXPECT_FALSE(subMissing);
    EXPECT_EQ(subMissing.Code(), BML_ERROR_UNAVAILABLE);

    EXPECT_EQ(BML::Mod::Detail::Export<LiveSevenMod>::OnUnload(liveSeven, 7), BML_OK);
    BML::Mod::Detail::Export<LiveSevenMod>::Destroy(liveSeven);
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
        EXPECT_EQ(g_Host.DispatchGame(401, BML_GAME_EVENT_START_LEVEL), BML_OK);
        if (mod.ThrowNext)
            throw BML::ResultError(BML_ERROR_NOT_FOUND, "listener aborted");
    });
    ASSERT_TRUE(hA);
    mod.SelfCancel = std::move(hA).Value();

    auto hB = mod.CtxCopy.Events().OnStartLevel([&] { mod.Trace.push_back(2); });
    ASSERT_TRUE(hB);
    mod.TargetB = std::move(hB).Value();

    // Also verify OnAnyGameEvent & Pre/Post command phase filtering.
    static_assert(std::is_same_v<decltype(BML::Mod::CommandEvent::Phase), BML::CommandEventPhase>);
    std::vector<BML::GameEvent> anySeen;
    std::vector<BML::CommandEventPhase> cmdPhases;
    auto hAny = mod.CtxCopy.Events().OnAnyGameEvent(
        [&](const BML::Context &, BML::GameEvent ev) { anySeen.push_back(ev); });
    auto hPre = mod.CtxCopy.Events().OnPreCommand(
        [&](const BML::Context &, const BML::Mod::CommandEvent &ev) { cmdPhases.push_back(ev.Phase); });
    auto hPost = mod.CtxCopy.Events().OnPostCommand(
        [&](const BML::Context &, const BML::Mod::CommandEvent &ev) {
            EXPECT_EQ(ev.Phase, BML::CommandEventPhase::Post);
            cmdPhases.push_back(ev.Phase);
        });
    ASSERT_TRUE(hAny && hPre && hPost);

    EXPECT_EQ(g_Host.DispatchGame(401, BML_GAME_EVENT_START_LEVEL), BML_OK);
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
    EXPECT_EQ(g_Host.DispatchGame(401, BML_GAME_EVENT_PAUSE_LEVEL), BML_ERROR_NOT_FOUND);
    EXPECT_EQ(mod.Trace.size(), 0u);
    EXPECT_EQ(g_Host.DispatchGame(401, BML_GAME_EVENT_PAUSE_LEVEL), BML_OK);
    EXPECT_EQ(mod.Trace.size(), 16u); // newly added ran on second dispatch; DispatchDepth stayed balanced!

    // Command phases
    const char *args[] = {"arg"};
    BML_CommandEvent cmdPre{sizeof(BML_CommandEvent), BML_COMMAND_EVENT_PRE, "cmd", "cmd", args, 1, 0};
    BML_CommandEvent cmdPost{sizeof(BML_CommandEvent), BML_COMMAND_EVENT_POST, "cmd", "cmd", args, 1, 0};
    EXPECT_EQ(g_Host.DispatchCommand(401, &cmdPre), BML_OK);
    EXPECT_EQ(g_Host.DispatchCommand(401, &cmdPost), BML_OK);
    ASSERT_EQ(cmdPhases.size(), 2u);
    EXPECT_EQ(cmdPhases[0], BML::CommandEventPhase::Pre);
    EXPECT_EQ(cmdPhases[1], BML::CommandEventPhase::Post);

    // Verify Scoped<EventHandle> cancels on destruction.
    {
        auto res = mod.CtxCopy.Events().OnDead([&] { mod.Trace.push_back(77); });
        ASSERT_TRUE(res);
        BML::Scoped<BML::EventHandle> scoped(std::move(res).Value());
        EXPECT_TRUE(scoped->IsValid());
    }
    EXPECT_EQ(g_Host.DispatchGame(401, BML_GAME_EVENT_DEAD), BML_OK);
    EXPECT_EQ(std::find(mod.Trace.begin(), mod.Trace.end(), 77), mod.Trace.end());

    EXPECT_EQ(BML::Mod::Detail::Export<BusMod>::OnUnload(instance, 401), BML_OK);
    BML::Mod::Detail::Export<BusMod>::Destroy(instance);
}

TEST(ModRuntime, HostRegistrationControlCoversAllFourPaths) {
    BML::Mod::Detail::OwnedRegistry registry;
    auto dummyCancel = [](const TestHostRegState &) { return BML_OK; };
    using Control = TestHostControl<decltype(dummyCancel)>;

    // 1. Synchronous immediate completion with host-owned release.
    {
        int cbRuns = 0;
        auto ctrl = std::make_shared<Control>(
            TestHostRegState{0, [&](const char *k, const void *, size_t sz) {
                                 ++cbRuns;
                                 EXPECT_STREQ(k, "k1");
                                 EXPECT_EQ(sz, 0u);
                             }},
            dummyCancel);
        uint64_t id = 0, gen = 0;
        ASSERT_EQ(registry.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&registry, id);
        ctrl->ArmSelfHostReference();

        InvokeTestHostCallback(ctrl, "k1", nullptr, 0);
        ctrl->MarkCompletedWithHostOwnedRelease();
        EXPECT_FALSE(registry.Empty());
        ctrl->OnHostRelease();
        EXPECT_EQ(cbRuns, 1);
        EXPECT_TRUE(ctrl->IsRetired());
        EXPECT_TRUE(registry.Empty());
    }

    // 2a. Rejected WITH host-owned release.
    {
        auto ctrl = std::make_shared<Control>(
            TestHostRegState{0, [](const char *, const void *, size_t) {
                                 FAIL() << "Callback must not run";
                             }},
            dummyCancel);
        uint64_t id = 0, gen = 0;
        ASSERT_EQ(registry.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&registry, id);
        ctrl->ArmSelfHostReference();

        ctrl->MarkRejectedWithHostOwnedRelease();
        ctrl->OnHostRelease();
        EXPECT_TRUE(ctrl->IsRetired());
        EXPECT_TRUE(registry.Empty());
    }

    // 2b. Aborted BEFORE host ownership: no leak/double-free, callback never runs.
    {
        auto destroyed = std::make_shared<bool>(false);
        {
            std::weak_ptr<Control> weak;
            {
                auto ctrl = std::make_shared<Control>(
                    TestHostRegState{0, [destroyed](const char *, const void *, size_t) {}},
                    dummyCancel);
                weak = ctrl;
                uint64_t id = 0, gen = 0;
                ASSERT_EQ(registry.Reserve(ctrl, id, gen), BML_OK);
                ctrl->BindReservation(&registry, id);
                ctrl->ArmSelfHostReference();
                ctrl->AbortBeforeHostOwnership();
                EXPECT_TRUE(ctrl->IsRetired());
            }
            EXPECT_TRUE(weak.expired());
        }
        EXPECT_TRUE(registry.Empty());
    }

    // 3. Concurrent writer finishes BEFORE handle is written back: stays Retired on safepoint release.
    {
        int cbRuns = 0;
        auto noCancel = [](const TestHostRegState &) {
            ADD_FAILURE() << "Retire must not cancel an already-released registration";
            return BML_OK;
        };
        using NoCancelControl = TestHostControl<decltype(noCancel)>;
        auto ctrl = std::make_shared<NoCancelControl>(
            TestHostRegState{0, [&](const char *, const void *, size_t) { ++cbRuns; }},
            noCancel);
        uint64_t id = 0, gen = 0;
        ASSERT_EQ(registry.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&registry, id);
        ctrl->ArmSelfHostReference();

        InvokeTestHostCallback(ctrl, "k3", nullptr, 0);
        ctrl->OnHostRelease();
        ctrl->MarkHostRegistered([](TestHostRegState &s) { s.Handle = 77u; });
        EXPECT_TRUE(ctrl->IsRetired());
        EXPECT_EQ(registry.RetireAll(), BML_OK);
        EXPECT_EQ(cbRuns, 1);
    }

    // 4. Normal queued registration: host cancel accepted does not permit destroy until OnHostRelease runs.
    {
        uint64_t cancelledReq = 0;
        auto recordCancel = [&](const TestHostRegState &s) {
            cancelledReq = s.Handle;
            return BML_OK;
        };
        using RecordCancelControl = TestHostControl<decltype(recordCancel)>;
        auto ctrl = std::make_shared<RecordCancelControl>(
            TestHostRegState{0, [](const char *, const void *, size_t) {}},
            recordCancel);
        BML::Mod::Detail::OwnedRegistry liveRegistry;
        uint64_t id = 0, gen = 0;
        ASSERT_EQ(liveRegistry.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&liveRegistry, id);
        ctrl->ArmSelfHostReference();
        ctrl->MarkHostRegistered([](TestHostRegState &s) { s.Handle = 99u; });
        EXPECT_TRUE(ctrl->IsActive());
        EXPECT_FALSE(ctrl->IsRetired());
        EXPECT_EQ(liveRegistry.RetireAll(), BML_ERROR_BUSY);
        EXPECT_EQ(cancelledReq, 99u);
        EXPECT_FALSE(ctrl->IsRetired());
        EXPECT_FALSE(liveRegistry.Empty());
        ctrl->OnHostRelease();
        EXPECT_TRUE(ctrl->IsRetired());
        EXPECT_TRUE(liveRegistry.Empty());
        EXPECT_EQ(liveRegistry.RetireAll(), BML_OK);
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
    ASSERT_EQ(list.Value().size(), 2u);
    static_assert(std::is_same_v<decltype(list.Value()[0].Kind), BML::ModKind>);
    static_assert(std::is_same_v<decltype(list.Value()[0].State), BML::ModState>);
    EXPECT_EQ(list.Value()[0].Kind, BML::ModKind::Native);
    EXPECT_EQ(list.Value()[0].State, BML::ModState::Loaded);
    EXPECT_EQ(list.Value()[1].Kind, BML::ModKind::Script);
    EXPECT_EQ(list.Value()[1].State, BML::ModState::Loaded);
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
    auto existsOk = ctx.Resources().Exists("ok.txt");
    ASSERT_TRUE(existsOk);
    EXPECT_TRUE(existsOk.Value());
    auto existsMissing = ctx.Resources().Exists("missing.txt");
    ASSERT_TRUE(existsMissing);
    EXPECT_FALSE(existsMissing.Value());
    g_Host.ResourceText.clear();
    auto emptyText = ctx.Resources().ReadText("empty.txt");
    ASSERT_TRUE(emptyText);
    EXPECT_TRUE(emptyText.Value().empty());

    g_Host.ForceReadResourceError = true;
    auto errText = ctx.Resources().ReadText("missing.txt");
    EXPECT_FALSE(errText);
    EXPECT_EQ(errText.Code(), BML_ERROR_RESOURCE_PERMISSION);
    auto errExists = ctx.Resources().Exists("missing.txt");
    EXPECT_FALSE(errExists);
    EXPECT_EQ(errExists.Code(), BML_ERROR_RESOURCE_PERMISSION);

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

TEST(ModRuntime, DelayedCleanupAndInFlightCallbackDeferRetirementWithoutRerunningUserUnload) {
    g_Host.Reset();
    static int userUnloadRuns = 0;
    static int dtorRuns = 0;
    userUnloadRuns = 0;
    dtorRuns = 0;

    struct DelayMod final : BML::Mod::Instance {
        ~DelayMod() noexcept override { ++dtorRuns; }
        void OnUnload(const BML::Context &) override { ++userUnloadRuns; }
    };

    // Part A: Host accepts cancel asynchronously (returns BML_OK without calling OnHostRelease yet).
    {
        void *instance = nullptr;
        ASSERT_EQ(BML::Mod::Detail::Export<DelayMod>::CreateWithOwner(511, "delay.cleanup", &instance),
                  BML_OK);
        auto *slot = static_cast<BML::Mod::Detail::ModSlot<DelayMod> *>(instance);
        int cancelHostCalls = 0;
        auto cancelFn = [&](const TestHostRegState &s) {
            ++cancelHostCalls;
            EXPECT_EQ(s.Handle, 91u);
            return BML_OK;
        };
        auto ctrl = std::make_shared<TestHostControl<decltype(cancelFn)>>(
            TestHostRegState{0, [](const char *, const void *, size_t) {}}, cancelFn);
        uint64_t id = 0, gen = 0;
        ASSERT_EQ(slot->Base.Owned.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&slot->Base.Owned, id);
        ctrl->ArmSelfHostReference();
        ctrl->MarkHostRegistered([](TestHostRegState &s) { s.Handle = 91u; });

        EXPECT_EQ(BML::Mod::Detail::Export<DelayMod>::OnUnload(instance, 511), BML_ERROR_BUSY);
        EXPECT_EQ(userUnloadRuns, 1);
        EXPECT_EQ(cancelHostCalls, 1);
        EXPECT_TRUE(slot->Base.UserUnloadSucceeded);
        EXPECT_FALSE(slot->Base.RetirementComplete);
        EXPECT_FALSE(slot->Base.CanDestroy());
        EXPECT_FALSE(slot->Base.Owned.Empty());
        EXPECT_FALSE(ctrl->IsRetired());

        // Retrying before OnHostRelease arrives stays busy, does not re-run user OnUnload, and does
        // not re-issue an accepted host cancel.
        EXPECT_EQ(BML::Mod::Detail::Export<DelayMod>::OnUnload(instance, 511), BML_ERROR_BUSY);
        EXPECT_EQ(userUnloadRuns, 1);
        EXPECT_EQ(cancelHostCalls, 1);
        EXPECT_FALSE(slot->Base.CanDestroy());
        EXPECT_EQ(dtorRuns, 0);

        // Late host release drains the record and enables final retirement without re-running OnUnload.
        ctrl->OnHostRelease();
        EXPECT_TRUE(ctrl->IsRetired());
        EXPECT_TRUE(slot->Base.Owned.Empty());

        EXPECT_EQ(BML::Mod::Detail::Export<DelayMod>::OnUnload(instance, 511), BML_OK);
        EXPECT_EQ(userUnloadRuns, 1);
        EXPECT_TRUE(slot->Base.RetirementComplete);
        EXPECT_TRUE(slot->Base.CanDestroy());
        BML::Mod::Detail::Export<DelayMod>::Destroy(instance);
        EXPECT_EQ(dtorRuns, 1);
    }

    // Part B: Even after OnHostRelease runs, an in-flight callback keeps IsRetired()==false and blocks Destroy.
    {
        userUnloadRuns = 0;
        dtorRuns = 0;
        void *instance = nullptr;
        ASSERT_EQ(BML::Mod::Detail::Export<DelayMod>::CreateWithOwner(512, "inflight.cb", &instance),
                  BML_OK);
        auto *slot = static_cast<BML::Mod::Detail::ModSlot<DelayMod> *>(instance);

        std::promise<void> enteredPromise;
        std::shared_future<void> entered = enteredPromise.get_future().share();
        std::promise<void> releasePromise;
        std::shared_future<void> release = releasePromise.get_future().share();

        auto weakHolder = std::make_shared<std::weak_ptr<void>>();
        std::function<int(const TestHostRegState &)> cancelFn = [&](const TestHostRegState &) {
            return BML_OK;
        };
        using DynControl = TestHostControl<std::function<int(const TestHostRegState &)>>;
        auto ctrl = std::make_shared<DynControl>(
            TestHostRegState{0, [&](const char *, const void *, size_t) {
                                 enteredPromise.set_value();
                                 release.wait();
                             }},
            cancelFn);
        *weakHolder = ctrl;
        std::weak_ptr<DynControl> weakCtrl = ctrl;
        uint64_t id = 0, gen = 0;
        ASSERT_EQ(slot->Base.Owned.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&slot->Base.Owned, id);
        ctrl->ArmSelfHostReference();
        ctrl->MarkHostRegistered([](TestHostRegState &s) { s.Handle = 92u; });

        std::thread cbThread([ctrl] { InvokeTestHostCallback(ctrl, "k.inflight", nullptr, 0); });
        entered.wait();

        ctrl->OnHostRelease();
        EXPECT_EQ(BML::Mod::Detail::Export<DelayMod>::OnUnload(instance, 512), BML_ERROR_BUSY);
        EXPECT_EQ(userUnloadRuns, 1);
        EXPECT_FALSE(weakCtrl.lock()->IsRetired());
        EXPECT_FALSE(slot->Base.Owned.Empty());
        EXPECT_FALSE(slot->Base.RetirementComplete);
        EXPECT_FALSE(slot->Base.CanDestroy());

        releasePromise.set_value();
        cbThread.join();

        EXPECT_TRUE(ctrl->IsRetired());
        EXPECT_TRUE(slot->Base.Owned.Empty());
        EXPECT_EQ(BML::Mod::Detail::Export<DelayMod>::OnUnload(instance, 512), BML_OK);
        EXPECT_EQ(userUnloadRuns, 1);
        EXPECT_TRUE(slot->Base.CanDestroy());
        BML::Mod::Detail::Export<DelayMod>::Destroy(instance);
        EXPECT_EQ(dtorRuns, 1);
    }
}

TEST(ModRuntime, NoexceptPathsDoNotCopyCallablesOrTerminateOnFailure) {
    g_Host.Reset();

    struct CopyBombCallback {
        std::shared_ptr<bool> ThrowOnCopy;
        int *Runs = nullptr;

        CopyBombCallback(std::shared_ptr<bool> throwOnCopy, int *runs)
            : ThrowOnCopy(std::move(throwOnCopy)), Runs(runs) {}
        CopyBombCallback(const CopyBombCallback &other)
            : ThrowOnCopy(other.ThrowOnCopy), Runs(other.Runs) {
            if (ThrowOnCopy && *ThrowOnCopy)
                throw std::bad_alloc();
        }
        CopyBombCallback(CopyBombCallback &&) noexcept = default;
        CopyBombCallback &operator=(CopyBombCallback &&) noexcept = default;
        void operator()(const char *, const void *, size_t) const {
            if (Runs)
                ++(*Runs);
        }
    };

    static int unloadCalls = 0;
    unloadCalls = 0;
    struct FaultMod final : BML::Mod::Instance {
        void OnUnload(const BML::Context &) override { ++unloadCalls; }
    };

    void *instance = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<FaultMod>::CreateWithOwner(521, "fault.mod", &instance),
              BML_OK);
    auto *slot = static_cast<BML::Mod::Detail::ModSlot<FaultMod> *>(instance);

    auto throwOnCopy = std::make_shared<bool>(false);
    int cbRuns = 0;
    int cancelAttempts = 0;

    // Retire runs without copying cancelFn, converts exception to retryable OOM, and keeps record.
    struct WeakCancel {
        std::shared_ptr<bool> ThrowOnCopy;
        int *Attempts = nullptr;
        std::shared_ptr<std::weak_ptr<TestHostControl<WeakCancel>>> Ctrl;

        WeakCancel(std::shared_ptr<bool> throwOnCopy, int *attempts,
                   std::shared_ptr<std::weak_ptr<TestHostControl<WeakCancel>>> ctrl)
            : ThrowOnCopy(std::move(throwOnCopy)), Attempts(attempts), Ctrl(std::move(ctrl)) {}
        WeakCancel(const WeakCancel &other)
            : ThrowOnCopy(other.ThrowOnCopy), Attempts(other.Attempts), Ctrl(other.Ctrl) {
            if (ThrowOnCopy && *ThrowOnCopy)
                throw std::bad_alloc();
        }
        WeakCancel(WeakCancel &&) noexcept = default;
        WeakCancel &operator=(WeakCancel &&) noexcept = default;
        int operator()(const TestHostRegState &) const {
            if (++(*Attempts) == 1)
                throw std::bad_alloc();
            if (auto locked = Ctrl->lock())
                locked->OnHostRelease();
            return BML_OK;
        }
    };
    using FaultControl = TestHostControl<WeakCancel>;
    auto weakHolder = std::make_shared<std::weak_ptr<FaultControl>>();
    auto cancelCtrl = std::make_shared<FaultControl>(
        TestHostRegState{0, CopyBombCallback(throwOnCopy, &cbRuns)},
        WeakCancel(throwOnCopy, &cancelAttempts, weakHolder));
    *weakHolder = cancelCtrl;
    *throwOnCopy = true;

    uint64_t id = 0, gen = 0;
    ASSERT_EQ(slot->Base.Owned.Reserve(cancelCtrl, id, gen), BML_OK);
    cancelCtrl->BindReservation(&slot->Base.Owned, id);
    cancelCtrl->ArmSelfHostReference();
    cancelCtrl->MarkHostRegistered([](TestHostRegState &s) { s.Handle = 303u; });

    EXPECT_EQ(BML::Mod::Detail::Export<FaultMod>::OnUnload(instance, 521),
              BML_ERROR_OUT_OF_MEMORY);
    EXPECT_EQ(unloadCalls, 1);
    EXPECT_EQ(cancelAttempts, 1);
    EXPECT_FALSE(slot->Base.Owned.Empty());
    EXPECT_FALSE(slot->Base.RetirementComplete);
    EXPECT_FALSE(slot->Base.CanDestroy());

    // Second OnUnload retries retirement cleanly without re-running user OnUnload.
    EXPECT_EQ(BML::Mod::Detail::Export<FaultMod>::OnUnload(instance, 521), BML_OK);
    EXPECT_EQ(unloadCalls, 1);
    EXPECT_EQ(cancelAttempts, 2);
    EXPECT_TRUE(slot->Base.Owned.Empty());
    EXPECT_TRUE(slot->Base.RetirementComplete);
    EXPECT_TRUE(slot->Base.CanDestroy());
    BML::Mod::Detail::Export<FaultMod>::Destroy(instance);
}

template <class Inst, class Ctx>
concept HasLegacyOnStartLevel = requires(Inst &inst, const Ctx &ctx) { inst.OnStartLevel(ctx); };

template <class Inst, class Ctx>
concept HasLegacyOnGameEvent = requires(Inst &inst, const Ctx &ctx) {
    inst.OnGameEvent(ctx, BML_GAME_EVENT_START_LEVEL);
};

template <class Inst, class Ctx>
concept HasLegacyOnModifyConfig = requires(Inst &inst, const Ctx &ctx,
                                           const BML::Mod::ConfigEvent &ev) {
    inst.OnModifyConfig(ctx, ev);
};

template <class Inst, class Ctx>
concept HasLegacyOnPreCommandExecute = requires(Inst &inst, const Ctx &ctx,
                                                const BML::Mod::CommandEvent &ev) {
    inst.OnPreCommandExecute(ctx, ev);
};

template <class Ctx> concept HasTransitionalLogInfo = requires(const Ctx &ctx) { ctx.LogInfo("x"); };
template <class Ctx> concept HasTransitionalOwner = requires(const Ctx &ctx) { ctx.Owner(); };
template <class Ctx>
concept HasTransitionalFindMod = requires(const Ctx &ctx) { ctx.FindMod("BML"); };
template <class Ctx>
concept HasTransitionalGetDir = requires(const Ctx &ctx) { ctx.GetDirectory(BML_DIR_GAME); };

TEST(ModRuntime, EventBusAndLegacyOverridesNeverDoubleDispatch) {
    g_Host.Reset();

    // 1. Mod::Instance has converged to 4 virtuals and Context has dropped transitional helpers.
    static_assert(!HasLegacyOnStartLevel<BML::Mod::Instance, BML::Context>);
    static_assert(!HasLegacyOnGameEvent<BML::Mod::Instance, BML::Context>);
    static_assert(!HasLegacyOnModifyConfig<BML::Mod::Instance, BML::Context>);
    static_assert(!HasLegacyOnPreCommandExecute<BML::Mod::Instance, BML::Context>);
    static_assert(!HasTransitionalLogInfo<BML::Context>);
    static_assert(!HasTransitionalOwner<BML::Context>);
    static_assert(!HasTransitionalFindMod<BML::Context>);
    static_assert(!HasTransitionalGetDir<BML::Context>);

    // 2. EventBus dispatches all structured and game events cleanly once per listener.
    {
        struct EventMod final : BML::Mod::Instance {
            int Start = 0, Cheat = 0, LoadObj = 0, PreCmd = 0, PostCmd = 0, AnyGame = 0;
            BML::EventHandle HStart;

            void OnLoad(const BML::Context &ctx) override {
                auto hs = ctx.Events().OnStartLevel([this] { ++Start; });
                ASSERT_TRUE(hs);
                HStart = std::move(hs).Value();
                ASSERT_TRUE(ctx.Events().OnCheatChanged([this](const BML::Mod::CheatEvent &ev) {
                    if (ev.Enabled)
                        ++Cheat;
                }));
                ASSERT_TRUE(ctx.Events().OnLoadObject([this](const BML::Mod::LoadObjectEvent &) {
                    ++LoadObj;
                }));
                ASSERT_TRUE(ctx.Events().OnPreCommand(
                    [this](const BML::Mod::CommandEvent &) { ++PreCmd; }));
                ASSERT_TRUE(ctx.Events().OnPostCommand(
                    [this](const BML::Mod::CommandEvent &) { ++PostCmd; }));
            }
        };

        void *inst = nullptr;
        ASSERT_EQ(BML::Mod::Detail::Export<EventMod>::CreateWithOwner(532, "event.mod", &inst),
                  BML_OK);
        auto *slot = static_cast<BML::Mod::Detail::ModSlot<EventMod> *>(inst);
        auto &mod = slot->ModInstance;
        ASSERT_EQ(BML::Mod::Detail::Export<EventMod>::OnLoad(inst, 532), BML_OK);

        EXPECT_EQ(g_Host.DispatchGame(532, BML_GAME_EVENT_START_LEVEL), BML_OK);
        EXPECT_EQ(g_Host.DispatchGame(532, BML_GAME_EVENT_PAUSE_LEVEL), BML_OK);
        BML_CheatEvent cheat{sizeof(BML_CheatEvent), 1};
        EXPECT_EQ(g_Host.DispatchCheat(532, &cheat), BML_OK);
        BML_LoadObjectEvent loadObj{sizeof(BML_LoadObjectEvent), "a.nmo", 0, "m", 0, 1, 1, 1, 0,
                                    nullptr, 0, 0};
        EXPECT_EQ(g_Host.DispatchLoadObject(532, &loadObj), BML_OK);
        const char *args[] = {"x"};
        BML_CommandEvent pre{sizeof(BML_CommandEvent), BML_COMMAND_EVENT_PRE, "c", "c", args, 1, 0};
        BML_CommandEvent post{sizeof(BML_CommandEvent), BML_COMMAND_EVENT_POST, "c", "c", args, 1, 0};
        EXPECT_EQ(g_Host.DispatchCommand(532, &pre), BML_OK);
        EXPECT_EQ(g_Host.DispatchCommand(532, &post), BML_OK);

        EXPECT_EQ(mod.Start, 1);
        EXPECT_EQ(mod.Cheat, 1);
        EXPECT_EQ(mod.LoadObj, 1);
        EXPECT_EQ(mod.PreCmd, 1);
        EXPECT_EQ(mod.PostCmd, 1);

        ASSERT_TRUE(mod.HStart.Cancel());
        const BML::Context ctx = BML::Mod::Detail::ContextAccess::Make(532, slot->Base.Generation);
        ASSERT_TRUE(ctx.Events().OnAnyGameEvent([&](BML::GameEvent) { ++mod.AnyGame; }));
        EXPECT_EQ(g_Host.DispatchGame(532, BML_GAME_EVENT_START_LEVEL), BML_OK);
        EXPECT_EQ(g_Host.DispatchGame(532, BML_GAME_EVENT_PAUSE_LEVEL), BML_OK);
        EXPECT_EQ(mod.AnyGame, 2);
        EXPECT_EQ(mod.Start, 1);

        EXPECT_EQ(BML::Mod::Detail::Export<EventMod>::OnUnload(inst, 532), BML_OK);
        BML::Mod::Detail::Export<EventMod>::Destroy(inst);
    }
}

TEST(ModRuntime, GameEventAndWildcardShareSnapshotOrderAndNestedVisibility) {
    g_Host.Reset();
    struct OrderMod final : BML::Mod::Instance {
        std::vector<std::string> Trace;
        bool Recursed = false;
    };

    void *inst = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<OrderMod>::CreateWithOwner(541, "order.mod", &inst), BML_OK);
    auto *slot = static_cast<BML::Mod::Detail::ModSlot<OrderMod> *>(inst);
    auto &mod = slot->ModInstance;
    const BML::Context ctx = BML::Mod::Detail::ContextAccess::Make(541, slot->Base.Generation);

    ASSERT_TRUE(ctx.Events().OnAnyGameEvent([&](BML::GameEvent ev) {
        if (ev == BML::GameEvent::StartLevel)
            mod.Trace.push_back("A1");
    }));
    ASSERT_TRUE(ctx.Events().OnStartLevel([&] {
        mod.Trace.push_back("S1");
        if (!mod.Recursed) {
            mod.Recursed = true;
            // New wildcard and specific listeners registered mid-dispatch must NOT run in the
            // outer loop, yet MUST appear in a nested dispatch cleanly.
            ASSERT_TRUE(ctx.Events().OnAnyGameEvent([&](BML::GameEvent ev) {
                if (ev == BML::GameEvent::StartLevel)
                    mod.Trace.push_back("A_late");
            }));
            ASSERT_TRUE(ctx.Events().OnStartLevel([&] { mod.Trace.push_back("S_late"); }));
            EXPECT_EQ(g_Host.DispatchGame(541, BML_GAME_EVENT_START_LEVEL), BML_OK);
        }
    }));
    ASSERT_TRUE(ctx.Events().OnAnyGameEvent([&](BML::GameEvent ev) {
        if (ev == BML::GameEvent::StartLevel)
            mod.Trace.push_back("A2");
    }));

    EXPECT_EQ(g_Host.DispatchGame(541, BML_GAME_EVENT_START_LEVEL), BML_OK);

    const std::vector<std::string> expected{
        "A1",
        "S1",
        // nested dispatch sees all 5 in exact registration order:
        "A1",
        "S1",
        "A2",
        "A_late",
        "S_late",
        // outer dispatch resumes only up to its initial snapshot boundary (3):
        "A2",
    };
    EXPECT_EQ(mod.Trace, expected);

    EXPECT_EQ(BML::Mod::Detail::Export<OrderMod>::OnUnload(inst, 541), BML_OK);
    BML::Mod::Detail::Export<OrderMod>::Destroy(inst);
}

TEST(ModRuntime, SameBinaryMultiTuDualInstancesShareSlotMapWithoutCrossTalk) {
    g_Host.Reset();
    EXPECT_EQ(BML::Tests::PeerTuSlotMapAddress(),
              static_cast<const void *>(&BML::Mod::Detail::ModSlotMap::Instance()));

    struct DualMod final : BML::Mod::Instance {};
    void *inst1 = nullptr;
    void *inst2 = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<DualMod>::CreateWithOwner(601, "tu.one", &inst1), BML_OK);
    ASSERT_EQ(BML::Mod::Detail::Export<DualMod>::CreateWithOwner(602, "tu.two", &inst2), BML_OK);

    auto *slot1 = static_cast<BML::Mod::Detail::ModSlot<DualMod> *>(inst1);
    auto *slot2 = static_cast<BML::Mod::Detail::ModSlot<DualMod> *>(inst2);
    const BML::Context ctx1 = BML::Mod::Detail::ContextAccess::Make(601, slot1->Base.Generation);
    const BML::Context ctx2 = BML::Mod::Detail::ContextAccess::Make(602, slot2->Base.Generation);

    EXPECT_EQ(BML::Tests::PeerTuReadOwnerId(ctx1), "tu.one");
    EXPECT_EQ(BML::Tests::PeerTuReadOwnerId(ctx2), "tu.two");

    int count1 = 0;
    int count2 = 0;
    auto h1Res = BML::Tests::PeerTuSubscribePauseLevel(ctx1, &count1);
    ASSERT_TRUE(h1Res);
    auto h1 = std::move(h1Res).Value();

    auto h2Res = ctx2.Events().OnPauseLevel([&] { ++count2; });
    ASSERT_TRUE(h2Res);
    auto h2 = std::move(h2Res).Value();

    EXPECT_EQ(g_Host.DispatchGame(601, BML_GAME_EVENT_PAUSE_LEVEL), BML_OK);
    EXPECT_EQ(count1, 1);
    EXPECT_EQ(count2, 0);

    EXPECT_EQ(g_Host.DispatchGame(602, BML_GAME_EVENT_PAUSE_LEVEL), BML_OK);
    EXPECT_EQ(count1, 1);
    EXPECT_EQ(count2, 1);

    EXPECT_TRUE(BML::Tests::PeerTuIsHandleValid(h2));
    EXPECT_EQ(BML::Tests::PeerTuCancelHandle(h2), BML_OK);
    EXPECT_FALSE(h2.IsValid());
    EXPECT_FALSE(BML::Tests::PeerTuIsHandleValid(h2));

    EXPECT_EQ(g_Host.DispatchGame(602, BML_GAME_EVENT_PAUSE_LEVEL), BML_OK);
    EXPECT_EQ(count2, 1);

    EXPECT_EQ(g_Host.DispatchGame(601, BML_GAME_EVENT_PAUSE_LEVEL), BML_OK);
    EXPECT_EQ(count1, 2);

    EXPECT_TRUE(h1.IsValid());
    EXPECT_EQ(BML::Mod::Detail::Export<DualMod>::OnUnload(inst1, 601), BML_OK);
    BML::Mod::Detail::Export<DualMod>::Destroy(inst1);
    EXPECT_FALSE(h1.IsValid());

    EXPECT_EQ(BML::Mod::Detail::Export<DualMod>::OnUnload(inst2, 602), BML_OK);
    BML::Mod::Detail::Export<DualMod>::Destroy(inst2);
}

TEST(ModRuntime, HostControlSelfCancelKeepsCaptureAliveUntilReleaseAndDestroysOnce) {
    BML::Mod::Detail::OwnedRegistry owned;

    struct CaptureTracker {
        std::atomic<int> *DtorCount = nullptr;
        std::vector<bool> *RetiredAtDtor = nullptr;
        std::weak_ptr<BML::Mod::Detail::ManagedRegistration> Ctrl;
        ~CaptureTracker() {
            if (RetiredAtDtor) {
                if (auto locked = Ctrl.lock())
                    RetiredAtDtor->push_back(locked->IsRetired());
            }
            if (DtorCount)
                ++(*DtorCount);
        }
    };

    std::atomic<int> dtorCount{0};
    std::vector<bool> retiredAtDtor;
    int selfCancelCode = BML_OK;
    int hostCancelCalls = 0;

    auto tracker = std::make_shared<CaptureTracker>();
    tracker->DtorCount = &dtorCount;
    tracker->RetiredAtDtor = &retiredAtDtor;
    std::weak_ptr<CaptureTracker> weakTracker = tracker;

    using DynControl = TestHostControl<std::function<int(const TestHostRegState &)>>;
    std::shared_ptr<DynControl> ctrl;
    ctrl = std::make_shared<DynControl>(
        TestHostRegState{0, [&, cap = std::move(tracker)](const char *, const void *, size_t) {
                             (void)cap;
                             selfCancelCode = ctrl->CancelFromHandle();
                         }},
        [&](const TestHostRegState &s) {
            ++hostCancelCalls;
            EXPECT_EQ(s.Handle, 777u);
            return BML_OK; // Delay OnHostRelease intentionally
        });
    weakTracker.lock()->Ctrl = ctrl;

    uint64_t id = 0, gen = 0;
    ASSERT_EQ(owned.Reserve(ctrl, id, gen), BML_OK);
    ctrl->BindReservation(&owned, id);
    ctrl->ArmSelfHostReference();
    ctrl->MarkHostRegistered([](TestHostRegState &s) { s.Handle = 777u; });

    InvokeTestHostCallback(ctrl, "k.selfcancel", nullptr, 0);
    EXPECT_EQ(selfCancelCode, BML_OK);
    EXPECT_EQ(hostCancelCalls, 1);
    EXPECT_FALSE(ctrl->IsRetired());
    EXPECT_FALSE(weakTracker.expired());
    EXPECT_EQ(dtorCount.load(), 0);
    EXPECT_FALSE(owned.Empty());
    EXPECT_EQ(owned.RetireAll(), BML_ERROR_BUSY);
    EXPECT_EQ(dtorCount.load(), 0);
    EXPECT_FALSE(weakTracker.expired());

    ctrl->OnHostRelease();
    EXPECT_TRUE(weakTracker.expired());
    EXPECT_EQ(dtorCount.load(), 1);
    ASSERT_EQ(retiredAtDtor.size(), 1u);
    EXPECT_FALSE(retiredAtDtor[0]); // Closure destructor finishes BEFORE IsRetired() flips true
    EXPECT_TRUE(ctrl->IsRetired());
    EXPECT_TRUE(owned.Empty());
    EXPECT_EQ(owned.RetireAll(), BML_OK);

    // Extra release/retire notifications remain idempotent.
    ctrl->OnHostRelease();
    EXPECT_EQ(ctrl->Retire(), BML_OK);
    EXPECT_EQ(dtorCount.load(), 1);
}

TEST(ModRuntime, EventBusClearAndCancelSafelyHandleNestedCancellationFromCaptureDestructor) {
    g_Host.Reset();

    struct TrackedClosure {
        int *Dtors = nullptr;
        std::shared_ptr<BML::Scoped<BML::EventHandle>> NestedCancelTarget;
        ~TrackedClosure() {
            if (Dtors)
                ++(*Dtors);
            NestedCancelTarget.reset();
        }
    };

    // Part A: EventChannel::Clear() during OnUnload destroys A's capture, cancelling B mid-Clear().
    {
        int dtorA = 0, dtorB = 0, dtorC = 0;
        struct ClearMod final : BML::Mod::Instance {};
        void *inst = nullptr;
        ASSERT_EQ(BML::Mod::Detail::Export<ClearMod>::CreateWithOwner(611, "clear.nested", &inst),
                  BML_OK);
        auto *slot = static_cast<BML::Mod::Detail::ModSlot<ClearMod> *>(inst);
        const BML::Context ctx = BML::Mod::Detail::ContextAccess::Make(611, slot->Base.Generation);

        auto hBRes = ctx.Events().OnStartLevel([t = std::make_shared<TrackedClosure>(&dtorB)] {});
        ASSERT_TRUE(hBRes);
        auto scopedB = std::make_shared<BML::Scoped<BML::EventHandle>>(std::move(hBRes).Value());

        auto hARes = ctx.Events().OnStartLevel(
            [t = std::make_shared<TrackedClosure>(&dtorA, std::move(scopedB))] {});
        ASSERT_TRUE(hARes);
        auto hCRes = ctx.Events().OnStartLevel([t = std::make_shared<TrackedClosure>(&dtorC)] {});
        ASSERT_TRUE(hCRes);

        EXPECT_EQ(BML::Mod::Detail::Export<ClearMod>::OnUnload(inst, 611), BML_OK);
        EXPECT_EQ(dtorA, 1);
        EXPECT_EQ(dtorB, 1);
        EXPECT_EQ(dtorC, 1);
        BML::Mod::Detail::Export<ClearMod>::Destroy(inst);
    }

    // Part B: Direct Handle::Cancel() destroys A's capture, cancelling B in the same channel.
    {
        int dtorA = 0, dtorB = 0, dtorC = 0;
        int hitsA = 0, hitsB = 0, hitsC = 0;
        struct CancelMod final : BML::Mod::Instance {};
        void *inst = nullptr;
        ASSERT_EQ(BML::Mod::Detail::Export<CancelMod>::CreateWithOwner(612, "cancel.nested", &inst),
                  BML_OK);
        auto *slot = static_cast<BML::Mod::Detail::ModSlot<CancelMod> *>(inst);
        const BML::Context ctx = BML::Mod::Detail::ContextAccess::Make(612, slot->Base.Generation);

        auto hBRes = ctx.Events().OnStartLevel(
            [&hitsB, t = std::make_shared<TrackedClosure>(&dtorB)] { ++hitsB; });
        ASSERT_TRUE(hBRes);
        auto hB = std::move(hBRes).Value();
        auto scopedB = std::make_shared<BML::Scoped<BML::EventHandle>>(hB);

        auto hARes = ctx.Events().OnStartLevel(
            [&hitsA, t = std::make_shared<TrackedClosure>(&dtorA, std::move(scopedB))] { ++hitsA; });
        ASSERT_TRUE(hARes);
        auto hA = std::move(hARes).Value();

        auto hCRes = ctx.Events().OnStartLevel(
            [&hitsC, t = std::make_shared<TrackedClosure>(&dtorC)] { ++hitsC; });
        ASSERT_TRUE(hCRes);
        auto hC = std::move(hCRes).Value();

        EXPECT_EQ(hA.Cancel().Code(), BML_OK);
        EXPECT_EQ(dtorA, 1);
        EXPECT_EQ(dtorB, 1);
        EXPECT_EQ(dtorC, 0);
        EXPECT_FALSE(hA.IsValid());
        EXPECT_FALSE(hB.IsValid());
        EXPECT_TRUE(hC.IsValid());

        EXPECT_EQ(g_Host.DispatchGame(612, BML_GAME_EVENT_START_LEVEL), BML_OK);
        EXPECT_EQ(hitsA, 0);
        EXPECT_EQ(hitsB, 0);
        EXPECT_EQ(hitsC, 1);

        EXPECT_EQ(BML::Mod::Detail::Export<CancelMod>::OnUnload(inst, 612), BML_OK);
        EXPECT_EQ(dtorC, 1);
        BML::Mod::Detail::Export<CancelMod>::Destroy(inst);
    }
}

TEST(ModRuntime, OverlappingCancelAndRetireIssueSingleHostCancelAndAllowRetryOnFailure) {
    using DynControl = TestHostControl<std::function<int(const TestHostRegState &)>>;

    // Part A: Overlapping Retire() while first host cancel is in flight never cancels twice.
    {
        BML::Mod::Detail::OwnedRegistry owned;
        std::atomic<int> hostCancelCalls{0};
        std::promise<void> enteredPromise;
        std::shared_future<void> entered = enteredPromise.get_future().share();
        std::promise<void> releasePromise;
        std::shared_future<void> release = releasePromise.get_future().share();

        std::shared_ptr<DynControl> ctrl;
        ctrl = std::make_shared<DynControl>(
            TestHostRegState{0, [](const char *, const void *, size_t) {}},
            [&](const TestHostRegState &s) {
                EXPECT_EQ(s.Handle, 888u);
                ++hostCancelCalls;
                enteredPromise.set_value();
                release.wait();
                ctrl->OnHostRelease();
                return BML_OK;
            });

        uint64_t id = 0, gen = 0;
        ASSERT_EQ(owned.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&owned, id);
        ctrl->ArmSelfHostReference();
        ctrl->MarkHostRegistered([](TestHostRegState &s) { s.Handle = 888u; });

        int t1Result = BML_ERROR_FAIL;
        std::thread t1([&] { t1Result = ctrl->Retire(); });
        entered.wait();

        EXPECT_EQ(ctrl->CancelFromHandle(), BML_ERROR_BUSY);
        EXPECT_EQ(owned.RetireAll(), BML_ERROR_BUSY);
        EXPECT_EQ(hostCancelCalls.load(), 1);

        releasePromise.set_value();
        t1.join();

        EXPECT_EQ(t1Result, BML_OK);
        EXPECT_EQ(hostCancelCalls.load(), 1);
        EXPECT_TRUE(ctrl->IsRetired());
        EXPECT_TRUE(owned.Empty());
    }

    // Part B: Failed host cancel resets in-flight guard so a subsequent retry can call host again.
    {
        BML::Mod::Detail::OwnedRegistry owned;
        int hostCancelCalls = 0;
        std::shared_ptr<DynControl> ctrl;
        ctrl = std::make_shared<DynControl>(
            TestHostRegState{0, [](const char *, const void *, size_t) {}},
            [&](const TestHostRegState &s) {
                EXPECT_EQ(s.Handle, 889u);
                if (++hostCancelCalls == 1)
                    return BML_ERROR_BUSY;
                ctrl->OnHostRelease();
                return BML_OK;
            });

        uint64_t id = 0, gen = 0;
        ASSERT_EQ(owned.Reserve(ctrl, id, gen), BML_OK);
        ctrl->BindReservation(&owned, id);
        ctrl->ArmSelfHostReference();
        ctrl->MarkHostRegistered([](TestHostRegState &s) { s.Handle = 889u; });

        EXPECT_EQ(owned.RetireAll(), BML_ERROR_BUSY);
        EXPECT_EQ(hostCancelCalls, 1);
        EXPECT_FALSE(ctrl->IsRetired());
        EXPECT_FALSE(owned.Empty());

        EXPECT_EQ(owned.RetireAll(), BML_OK);
        EXPECT_EQ(hostCancelCalls, 2);
        EXPECT_TRUE(ctrl->IsRetired());
        EXPECT_TRUE(owned.Empty());
    }
}
