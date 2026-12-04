#include <gtest/gtest.h>

#include "CommandSeg.h"
#include "Segment.h"

#include <BML/BML.h>

#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

struct SegmentTestAccess {
    static std::shared_ptr<Segment::session> InstallSession(Segment &seg, int level,
                                                            int sectorCount) {
        auto s = std::make_shared<Segment::session>(level, sectorCount);
        seg.session_ = s;
        return s;
    }
};

// Stub out ImGui rendering while keeping real SegmentGui visibility state.
void SegmentGui::update(const BML::Bui::Frame &) {}

namespace {

struct RegisteredCommand {
    BML_CommandHandle Handle = 0;
    BML_CommandDefinition Def{};
    std::string Name;
};

struct MockHost {
    BML_ModContextHandle ValidContext = 701;
    std::string OwnerId = "Segment";
    std::vector<RegisteredCommand> Commands;
    BML_CommandHandle NextCommandHandle = 1;

    void Reset() {
        ValidContext = 701;
        Commands.clear();
        NextCommandHandle = 1;
    }
};

MockHost g_Host;

const BML_ModContextInterface g_ContextApi{
    BML_IFACE_HEADER(BML_ModContextInterface, BML_MOD_CONTEXT_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ModHandle *out) -> int {
        if (!h || !out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = 66;
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle h, BML_ModHandle mod, BML_ModVisitor visitor,
                          void *ud) -> int {
        if (!h || !visitor)
            return BML_ERROR_INVALID_PARAMETER;
        const BML_ModDefinition def{sizeof(def), g_Host.OwnerId.c_str(), "Segment", "2.1.6", "BML",
                                    "Test",      BML_VERSION,            nullptr,   0,
                                    sizeof(BML_ModDependency)};
        const BML_ModInfo info{sizeof(info), mod, BML_MOD_KIND_NATIVE, BML_MOD_STATE_LOADED, &def, ""};
        return visitor(ud, &info);
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, BML_ModHandle *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_ModVisitor, void *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, const char *, size_t) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t, char *, size_t, size_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, char *, size_t, size_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, void *, size_t, size_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const char *, uint32_t *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
};

const BML_GameplayInterface g_GameplayApi{
    BML_IFACE_HEADER(BML_GameplayInterface, BML_GAMEPLAY_INTERFACE_ID, 1, 0),
    BML::Detail::Cdecl<[](BML_GameplayLevelState *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](BML_GameplayEnergyState *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](size_t *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](size_t, BML_GameplayCatalogEntry *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](size_t *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](size_t, BML_GameplayCheckpoint *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](size_t *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](size_t, BML_GameplayResetpoint *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](int *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](int *) -> int { return BML_ERROR_UNAVAILABLE; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_BallTypeDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_FloorTypeDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_ModulBallDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_ModulConvexDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_TrafoDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_ModulDefinition *) -> int {
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_GameplayState *out) -> int {
        *out = {sizeof(BML_GameplayState), 1, 0, 1};
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, uint32_t) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle) -> int { return BML_OK; }>::Call,
};

const BML_CommandInterfaceV2 g_CommandApi{
    BML_IFACE_HEADER(BML_CommandInterfaceV2, BML_COMMAND_INTERFACE_ID,
                     BML_COMMAND_INTERFACE_MAJOR, BML_COMMAND_INTERFACE_MINOR),
    BML::Detail::Cdecl<[](BML_ModContextHandle, const BML_CommandDefinition *def,
                          BML_CommandHandle *out) -> int {
        *out = g_Host.NextCommandHandle++;
        g_Host.Commands.push_back({*out, *def, def->Name});
        return BML_OK;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_CommandHandle handle) -> int {
        for (auto it = g_Host.Commands.begin(); it != g_Host.Commands.end(); ++it) {
            if (it->Handle == handle) {
                if (it->Def.Release)
                    it->Def.Release(it->Def.UserData);
                g_Host.Commands.erase(it);
                return BML_OK;
            }
        }
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](BML_ModContextHandle, BML_CommandHandle, int) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](BML_CommandVisitor, void *) -> int { return BML_OK; }>::Call,
    BML::Detail::Cdecl<[](const char *, BML_CommandVisitor, void *) -> int {
        return BML_ERROR_NOT_FOUND;
    }>::Call,
    BML::Detail::Cdecl<[](const char *, int *) -> int { return BML_OK; }>::Call,
};

} // namespace

int BML_CDECL BML_GetInterface(const char *id, uint16_t major, const void **out) {
    if (!id || !out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    const void *table = nullptr;
    uint16_t expectedMajor = 1;
    if (std::strcmp(id, BML_MOD_CONTEXT_INTERFACE_ID) == 0)
        table = &g_ContextApi;
    else if (std::strcmp(id, BML_GAMEPLAY_INTERFACE_ID) == 0)
        table = &g_GameplayApi;
    else if (std::strcmp(id, BML_COMMAND_INTERFACE_ID) == 0) {
        table = &g_CommandApi;
        expectedMajor = BML_COMMAND_INTERFACE_MAJOR;
    } else
        return BML_ERROR_NOT_FOUND;
    if (major != expectedMajor)
        return BML_ERROR_VERSION_MISMATCH;
    *out = table;
    return BML_OK;
}

void BML_CDECL BML_FreeString(char *str) { std::free(str); }
char *BML_CDECL BML_ReadTextFileUtf8(const char *) { return nullptr; }
int BML_CDECL BML_WriteTextFileUtf8(const char *, const char *) { return 0; }

namespace {

TEST(SegmentCommandBehaviorTest, ClearShowHideAndCompletionMutateRealSessionState) {
    g_Host.Reset();
    void *slot = nullptr;
    ASSERT_EQ(BML::Mod::Detail::Export<Segment>::CreateWithOwner(
                  g_Host.ValidContext, g_Host.OwnerId, &slot),
              BML_OK);
    const uint64_t gen = static_cast<BML::Mod::Detail::ModSlot<Segment> *>(slot)->Base.Generation;
    Segment &seg = static_cast<BML::Mod::Detail::ModSlot<Segment> *>(slot)->ModInstance;
    const auto ctx = BML::Mod::Detail::ContextAccess::Make(g_Host.ValidContext, gen);

    auto session = SegmentTestAccess::InstallSession(seg, 1, 2);
    session->state.segment_target(0) = 12.5f;
    session->state.segment_target(1) = 24.0f;
    session->gui.set_visible(true);

    CommandSeg::Register(ctx, seg);
    ASSERT_EQ(g_Host.Commands.size(), 1u);
    const auto &cmd = g_Host.Commands.front();

    auto invoke = [&](const char *arg) {
        const char *args[] = {arg};
        BML_CommandInvocation inv{
            sizeof(inv), "segment", "seg", 1, args, nullptr, 0, nullptr, nullptr};
        EXPECT_EQ(cmd.Def.Execute(cmd.Def.UserData, &inv), BML_COMMAND_STATUS_SUCCESS);
    };

    invoke("clear");
    EXPECT_LT(session->state.segment_target(0), 0.0f);
    EXPECT_LT(session->state.segment_target(1), 0.0f);

    invoke("hide");
    EXPECT_FALSE(session->gui.visible_);

    invoke("show");
    EXPECT_TRUE(session->gui.visible_);

    // Tab completion expects 1 active argument ("") and nothing after subcommand.
    auto complete = [&](const std::vector<const char *> &args) {
        BML_CommandCompletionRequest req{sizeof(req),
                                         "segment",
                                         "seg",
                                         args.size(),
                                         args.data(),
                                         args.empty() ? 0 : args.size() - 1,
                                         args.empty() ? "" : args.back()};
        std::vector<std::string> items;
        BML_CommandCompletion comp{
            sizeof(comp), &items,
            BML::Detail::Cdecl<[](void *ud, const char *t, size_t len) -> int {
                static_cast<std::vector<std::string> *>(ud)->emplace_back(t, len);
                return BML_OK;
            }>::Call};
        EXPECT_EQ(cmd.Def.Complete(cmd.Def.UserData, &req, &comp), BML_OK);
        return items;
    };
    EXPECT_EQ(complete({""}), (std::vector<std::string>{"clear"}));
    EXPECT_TRUE(complete({"clear", ""}).empty());

    (void)BML::Mod::Detail::Export<Segment>::OnUnload(slot, g_Host.ValidContext);
    BML::Mod::Detail::Export<Segment>::Destroy(slot);
}

} // namespace
