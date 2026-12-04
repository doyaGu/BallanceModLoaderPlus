#include "BML/Mod.hpp"
#include <gtest/gtest.h>
#include <cstring>
#include <vector>

namespace {
int declarations = 0, constructions = 0, destructions = 0, starts = 0;
bool failDeclaration = false;

struct MockGameSub {
    BML_EventHandle Handle = 0;
    BML_ModContextHandle Context = 0;
    uint32_t Event = 0;
    BML_GameEventCallback Callback = nullptr;
    void *UserData = nullptr;
    BML_EventReleaseCallback Release = nullptr;
};
std::vector<MockGameSub> g_GameSubs;
BML_EventHandle g_NextEventHandle = 1;

const BML_EventInterface g_EventApi{
    BML_IFACE_HEADER(BML_EventInterface, BML_EVENT_INTERFACE_ID, BML_EVENT_INTERFACE_MAJOR,
                     BML_EVENT_INTERFACE_MINOR),
    BML::Detail::Cdecl<[](BML_ModContextHandle ctx, const BML_GameEventSubscription *sub,
                          BML_EventHandle *out) -> int {
        if (!sub || !out || !sub->Callback)
            return BML_ERROR_INVALID_PARAMETER;
        const BML_EventHandle handle = g_NextEventHandle++;
        g_GameSubs.push_back({handle, ctx, sub->Event, sub->Callback, sub->UserData, sub->Release});
        *out = handle;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_CheatEventSubscription *,
                          BML_EventHandle *) -> int { return BML_ERROR_NOT_IMPLEMENTED; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_LoadObjectEventSubscription *,
                          BML_EventHandle *) -> int { return BML_ERROR_NOT_IMPLEMENTED; }>::Call,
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
        for (auto it = g_GameSubs.begin(); it != g_GameSubs.end(); ++it) {
            if (it->Handle == handle && it->Context == ctx) {
                auto release = it->Release;
                void *ud = it->UserData;
                g_GameSubs.erase(it);
                if (release)
                    release(ud);
                return BML_OK;
            }
        }
        return BML_ERROR_INVALID_HANDLE;
    }>::Call,
};

std::string ModId() {
    ++declarations;
    if (failDeclaration)
        throw std::bad_alloc();
    return "example.inline-definition-longer-than-SSO";
}

class InlineMod final : public BML::Mod::Instance {
  public:
    InlineMod() { ++constructions; }
    ~InlineMod() noexcept override { ++destructions; }
    void OnLoad(const BML::Context &ctx) override {
        ASSERT_TRUE(ctx.Events().OnStartLevel([this] { ++starts; }));
    }
};
} // namespace

int BML_CDECL BML_GetInterface(const char *id, uint16_t major, const void **out) {
    *out = nullptr;
    if (id && std::strcmp(id, BML_EVENT_INTERFACE_ID) == 0) {
        if (major != BML_EVENT_INTERFACE_MAJOR)
            return BML_ERROR_VERSION_MISMATCH;
        *out = &g_EventApi;
        return BML_OK;
    }
    return BML_ERROR_NOT_FOUND;
}

BML_DEFINE_MOD(InlineMod, {
                              .Id = ModId(),
                              .Name = "内联声明与 \"quoted\" 名称",
                              .Version = "1.2.3",
                              .Dependencies = {{std::string("example.provider-longer-than-SSO"),
                                                std::string("2.0.0")},
                                               {"example.optional", "", true}},
                          })

TEST(ModDefinition, InlineFieldsAreLazyOwnedAndUseTheExistingProtocol) {
    const BML_ModInterfaceV2 *api = reinterpret_cast<const BML_ModInterfaceV2 *>(1);
    EXPECT_EQ(BML_GetModInterface(BML_MOD_INTERFACE_MAJOR + 1, &api), BML_ERROR_VERSION_MISMATCH);
    EXPECT_EQ(api, nullptr);
    EXPECT_EQ(BML_GetModInterface(BML_MOD_INTERFACE_MAJOR, nullptr), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(declarations, 0);

    failDeclaration = true;
    EXPECT_EQ(BML_GetModInterface(BML_MOD_INTERFACE_MAJOR, &api), BML_ERROR_OUT_OF_MEMORY);
    EXPECT_EQ(api, nullptr);
    EXPECT_EQ(constructions, 0);

    failDeclaration = false;
    ASSERT_EQ(BML_GetModInterface(BML_MOD_INTERFACE_MAJOR, &api), BML_OK);
    const auto *first = api;
    ASSERT_EQ(BML_GetModInterface(BML_MOD_INTERFACE_MAJOR, &api), BML_OK);
    EXPECT_EQ(api, first);
    EXPECT_EQ(declarations, 2);
    EXPECT_EQ(constructions, 0);
    const auto &definition = *api->Definition;
    EXPECT_STREQ(definition.Id, "example.inline-definition-longer-than-SSO");
    EXPECT_STREQ(definition.Name, "内联声明与 \"quoted\" 名称");
    EXPECT_STREQ(definition.Version, "1.2.3");
    EXPECT_STREQ(definition.Author, "");
    EXPECT_STREQ(definition.Description, "");
    EXPECT_STREQ(definition.MinimumLoaderVersion, "");
    ASSERT_EQ(definition.DependencyCount, 2u);
    ASSERT_EQ(definition.DependencyStride, sizeof(BML_ModDependency));
    EXPECT_STREQ(definition.Dependencies[0].Id, "example.provider-longer-than-SSO");
    EXPECT_STREQ(definition.Dependencies[0].MinimumVersion, "2.0.0");
    EXPECT_EQ(definition.Dependencies[0].Optional, 0u);
    EXPECT_EQ(definition.Dependencies[1].Optional, 1u);
    EXPECT_NE(api->Callbacks->OnLoad, nullptr);
    EXPECT_NE(api->Callbacks->OnUnload, nullptr);
    EXPECT_EQ(api->Callbacks->OnProcess, nullptr);
    EXPECT_EQ(api->Callbacks->OnRender, nullptr);

    void *instance = nullptr;
    ASSERT_EQ(api->Create(123, &instance), BML_OK);
    ASSERT_NE(instance, nullptr);
    EXPECT_EQ(constructions, 1);
    EXPECT_EQ(api->Callbacks->OnLoad(instance, 123), BML_OK);
    ASSERT_EQ(g_GameSubs.size(), 1u);
    const BML_GameEventPayload payload{sizeof(payload), BML_GAME_EVENT_START_LEVEL};
    EXPECT_EQ(g_GameSubs[0].Callback(g_GameSubs[0].UserData, 123, &payload), BML_OK);
    EXPECT_EQ(starts, 1);
    EXPECT_EQ(api->Callbacks->OnUnload(instance, 123), BML_OK);
    EXPECT_TRUE(g_GameSubs.empty());
    api->Destroy(instance);
    EXPECT_EQ(destructions, 1);
    EXPECT_STREQ(api->Definition->Id, "example.inline-definition-longer-than-SSO");
}
