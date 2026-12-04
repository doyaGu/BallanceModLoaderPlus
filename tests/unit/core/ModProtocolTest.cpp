#include "BML/Mod.hpp"
#include <gtest/gtest.h>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
int factories = 0, constructors = 0, destructors = 0, processes = 0, starts = 0;
bool failFactory = false, failConstructor = false, failProcess = false;

struct MockEventSub {
    BML_EventHandle Handle = 0;
    BML_ModContextHandle Context = 0;
    uint32_t GameEvent = 0;
    BML_GameEventCallback GameCb = nullptr;
    BML_LoadObjectEventCallback LoadObjectCb = nullptr;
    void *UserData = nullptr;
    BML_EventReleaseCallback Release = nullptr;
};
std::vector<MockEventSub> g_EventSubs;
BML_EventHandle g_NextEventHandle = 1;

const BML_EventInterface g_EventApi{
    BML_IFACE_HEADER(BML_EventInterface, BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR,
                     BML_EVENT_INTERFACE_MINOR),
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_GameEventSubscription *sub,
                          BML_EventHandle *out) -> int {
        if (!sub || !out || !sub->Callback)
            return BML_ERROR_INVALID_PARAMETER;
        const BML_EventHandle handle = g_NextEventHandle++;
        g_EventSubs.push_back({handle, ctx, sub->Event, sub->Callback, nullptr, sub->UserData,
                               sub->Release});
        *out = handle;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_CheatEventSubscription *,
                          BML_EventHandle *) -> int { return BML_ERROR_NOT_IMPLEMENTED; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_LoadObjectEventSubscription *sub,
                          BML_EventHandle *out) -> int {
        if (!sub || !out || !sub->Callback)
            return BML_ERROR_INVALID_PARAMETER;
        const BML_EventHandle handle = g_NextEventHandle++;
        g_EventSubs.push_back(
            {handle, ctx, 0, nullptr, sub->Callback, sub->UserData, sub->Release});
        *out = handle;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_LoadScriptEventSubscription *,
                          BML_EventHandle *) -> int { return BML_ERROR_NOT_IMPLEMENTED; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_CommandEventSubscription *,
                          BML_EventHandle *) -> int { return BML_ERROR_NOT_IMPLEMENTED; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_ConfigEventSubscription *,
                          BML_EventHandle *) -> int { return BML_ERROR_NOT_IMPLEMENTED; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_PhysicalizeEventSubscription *,
                          BML_EventHandle *) -> int { return BML_ERROR_NOT_IMPLEMENTED; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_ObjectEventSubscription *,
                          BML_EventHandle *) -> int { return BML_ERROR_NOT_IMPLEMENTED; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, BML_EventHandle handle) -> int {
        for (auto it = g_EventSubs.begin(); it != g_EventSubs.end(); ++it) {
            if (it->Handle == handle && it->Context == ctx) {
                auto release = it->Release;
                void *ud = it->UserData;
                g_EventSubs.erase(it);
                if (release)
                    release(ud);
                return BML_OK;
            }
        }
        return BML_ERROR_INVALID_HANDLE;
    }>::Call,
};

class SampleMod final : public BML::Mod::Instance {
  public:
    SampleMod() {
        if (failConstructor)
            throw std::bad_alloc();
        ++constructors;
    }
    ~SampleMod() noexcept override { ++destructors; }
    void OnLoad(const BML::Context &ctx) override {
        ASSERT_TRUE(ctx.Events().OnStartLevel([this] { ++starts; }));
    }
    void OnProcess(const BML::Context &ctx) override {
        EXPECT_TRUE(ctx.IsValid());
        if (failProcess)
            throw std::runtime_error("business failure");
        ++processes;
    }
};
BML::Mod::Definition Define() {
    ++factories;
    if (failFactory)
        throw std::bad_alloc();
    return {"short",
            "SSO",
            "1.0.0",
            "author",
            "description longer than the usual short string buffer",
            "",
            {{"base", "1.2.3", false}, {"optional", "", true}}};
}
int BML_CDECL Owner(BML_ModContextHandle h, BML_ModHandle *out) {
    if (h != 123)
        return BML_ERROR_INVALID_HANDLE;
    *out = 42;
    return BML_OK;
}
const BML_ModContextInterface host{
    BML_IFACE_HEADER(BML_ModContextInterface, BML_MOD_CONTEXT_INTERFACE_ID, 1, 0),
    Owner,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ModHandle, BML_ModVisitor, void *) {
        return BML_ERROR_NOT_IMPLEMENTED;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, BML_ModHandle *) {
        return BML_ERROR_NOT_IMPLEMENTED;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ModVisitor, void *) {
        return BML_ERROR_NOT_IMPLEMENTED;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, const char *, size_t) {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, char *, size_t, size_t *) {
        return BML_ERROR_NOT_IMPLEMENTED;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, char *, size_t, size_t *) {
        return BML_ERROR_NOT_IMPLEMENTED;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, void *, size_t, size_t *) {
        return BML_ERROR_NOT_IMPLEMENTED;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, uint32_t *) {
        return BML_ERROR_NOT_IMPLEMENTED;
    }>::Call};
} // namespace

int BML_CDECL BML_GetInterface(const char *id, uint16_t major, const void **out) {
    *out = nullptr;
    if (std::strcmp(id, BML_MOD_CONTEXT_INTERFACE_ID) == 0) {
        if (major != 1)
            return BML_ERROR_VERSION_MISMATCH;
        *out = &host;
        return BML_OK;
    }
    if (std::strcmp(id, BML_EVENT_INTERFACE_ID) == 0) {
        if (major != BML_EVENT_INTERFACE_MAJOR)
            return BML_ERROR_VERSION_MISMATCH;
        *out = &g_EventApi;
        return BML_OK;
    }
    return BML_ERROR_NOT_FOUND;
}
BML_DEFINE_MOD(SampleMod, Define)

TEST(ModProtocol, QueryMetadataAndModuleLocalTrampolines) {
    g_EventSubs.clear();
    const BML_ModInterfaceV2 *api = reinterpret_cast<const BML_ModInterfaceV2 *>(1);
    EXPECT_EQ(BML_GetModInterface(BML_MOD_INTERFACE_MAJOR + 1, &api), BML_ERROR_VERSION_MISMATCH);
    EXPECT_EQ(api, nullptr);
    EXPECT_EQ(factories, 0);
    EXPECT_EQ(BML_GetModInterface(BML_MOD_INTERFACE_MAJOR, nullptr), BML_ERROR_INVALID_PARAMETER);

    failFactory = true;
    EXPECT_EQ(BML_GetModInterface(BML_MOD_INTERFACE_MAJOR, &api), BML_ERROR_OUT_OF_MEMORY);
    EXPECT_EQ(api, nullptr);
    EXPECT_EQ(constructors, 0);
    failFactory = false;
    ASSERT_EQ(BML_GetModInterface(BML_MOD_INTERFACE_MAJOR, &api), BML_OK);
    ASSERT_NE(api, nullptr);
    const auto *first = api;
    ASSERT_EQ(BML_GetModInterface(BML_MOD_INTERFACE_MAJOR, &api), BML_OK);
    EXPECT_EQ(api, first);
    EXPECT_EQ(factories, 2);
    EXPECT_EQ(constructors, 0);
    EXPECT_STREQ(api->Definition->Id, "short");
    EXPECT_STREQ(api->Definition->Name, "SSO");
    EXPECT_STREQ(api->Definition->Dependencies[0].Id, "base");
    EXPECT_STREQ(api->Definition->Dependencies[0].MinimumVersion, "1.2.3");
    EXPECT_EQ(api->Definition->Dependencies[1].Optional, 1u);
    EXPECT_NE(api->Callbacks->OnLoad, nullptr);
    EXPECT_NE(api->Callbacks->OnUnload, nullptr);
    EXPECT_EQ(api->Callbacks->OnRender, nullptr);
    EXPECT_NE(api->Callbacks->OnProcess, nullptr);
    EXPECT_EQ(api->Callbacks->StructSize, sizeof(BML_ModCallbacksV2));

    void *instance = reinterpret_cast<void *>(1);
    failConstructor = true;
    EXPECT_EQ(api->Create(123, &instance), BML_ERROR_OUT_OF_MEMORY);
    EXPECT_EQ(instance, nullptr);
    EXPECT_EQ(destructors, 0);
    failConstructor = false;
    ASSERT_EQ(api->Create(123, &instance), BML_OK);
    ASSERT_NE(instance, nullptr);
    EXPECT_EQ(constructors, 1);
    EXPECT_EQ(api->Callbacks->OnLoad(instance, 123), BML_OK);
    EXPECT_EQ(api->Callbacks->OnProcess(instance, 123), BML_OK);
    EXPECT_EQ(processes, 1);
    failProcess = true;
    EXPECT_EQ(api->Callbacks->OnProcess(instance, 123), BML_ERROR_FAIL);
    failProcess = false;

    ASSERT_EQ(g_EventSubs.size(), 1u);
    EXPECT_EQ(g_EventSubs[0].GameEvent, BML_GAME_EVENT_START_LEVEL);
    BML_GameEventPayload payload{sizeof(payload), BML_GAME_EVENT_START_LEVEL};
    EXPECT_EQ(g_EventSubs[0].GameCb(g_EventSubs[0].UserData, 123, &payload), BML_OK);
    EXPECT_EQ(starts, 1);
    payload.StructSize = sizeof(size_t);
    EXPECT_EQ(g_EventSubs[0].GameCb(g_EventSubs[0].UserData, 123, &payload),
              BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(starts, 1);

    EXPECT_EQ(api->Callbacks->OnUnload(instance, 123), BML_OK);
    EXPECT_TRUE(g_EventSubs.empty());
    api->Destroy(instance);
    EXPECT_EQ(destructors, 1);
}

TEST(ModProtocol, BufferGrowthHasBoundedRetriesAndNoPartialResult) {
    int reads = 0;
    auto result = BML::Detail::ReadBuffer<std::string>([&](char *, size_t, size_t *required) {
        *required = static_cast<size_t>(++reads);
        return BML_ERROR_BUFFER_TOO_SMALL;
    });
    EXPECT_EQ(reads, 3); // measure, initial read, one retry
    EXPECT_EQ(result.Code(), BML_ERROR_BUFFER_TOO_SMALL);
    EXPECT_FALSE(result.HasValue());
    auto empty =
        BML::Detail::ReadBuffer<std::string>([](char *buffer, size_t size, size_t *required) {
            *required = 1;
            if (!size)
                return BML_ERROR_BUFFER_TOO_SMALL;
            *buffer = 0;
            return BML_OK;
        });
    ASSERT_TRUE(empty);
    EXPECT_TRUE(empty->empty());
}

TEST(ModProtocol, BorrowedEventConversionDoesNotOwnOrCopyPayload) {
    g_EventSubs.clear();
    struct Receiver : BML::Mod::Instance {
        const char *Expected = nullptr;
        int Received = 0;

        void OnLoad(const BML::Context &ctx) override {
            ASSERT_TRUE(ctx.Events().OnLoadObject(
                [this](const BML::Context &, const BML::Mod::LoadObjectEvent &event) {
                    ++Received;
                    EXPECT_EQ(event.Filename.data(), Expected);
                    EXPECT_EQ(event.Objects.size(), 1u);
                }));
        }
    };

    const BML_ModInterfaceV2 *api = nullptr;
    ASSERT_EQ(BML_GetModInterface(BML_MOD_INTERFACE_MAJOR, &api), BML_OK);
    void *instance = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<Receiver>::Create(123, &instance), BML_OK);
    ASSERT_NE(instance, nullptr);
    auto *slot = static_cast<BML::Mod::Detail::ModSlot<Receiver> *>(instance);
    const char filename[] = "Unicode-地图.nmo";
    slot->ModInstance.Expected = filename;

    EXPECT_EQ(BML::Mod::Detail::Export<Receiver>::OnLoad(instance, 123), BML_OK);
    ASSERT_EQ(g_EventSubs.size(), 1u);
    ASSERT_NE(g_EventSubs[0].LoadObjectCb, nullptr);

    const BML_ObjectRef object{1, 2, 3};
    BML_LoadObjectEvent event{};
    event.StructSize = sizeof(event);
    event.Filename = filename;
    event.Objects = &object;
    event.ObjectCount = 1;
    EXPECT_EQ(g_EventSubs[0].LoadObjectCb(g_EventSubs[0].UserData, 123, &event), BML_OK);
    EXPECT_EQ(slot->ModInstance.Received, 1);
    event.StructSize = sizeof(size_t);
    EXPECT_EQ(g_EventSubs[0].LoadObjectCb(g_EventSubs[0].UserData, 123, &event),
              BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(BML::Mod::Detail::Export<Receiver>::OnUnload(instance, 123), BML_OK);
    EXPECT_TRUE(g_EventSubs.empty());
    BML::Mod::Detail::Export<Receiver>::Destroy(instance);
}
