#include "BML/Command.hpp"

#include <gtest/gtest.h>

#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct HostState {
    bool Registered = false;
    bool Enabled = true;
    bool ReturnInvalidHandle = false;
    bool DeferRelease = false;
    int UnregisterStatus = BML_OK;
    int ContextStatus = BML_OK;
    BML_CommandHandle NextHandle = 0;
    BML_CommandHandle Handle = BML_COMMAND_INVALID_HANDLE;
    std::string Name;
    std::string Alias;
    std::string Description;
    std::string Usage;
    std::string Category;
    BML_CommandFlags Flags = BML_COMMAND_NONE;
    void *UserData = nullptr;
    BML_CommandExecute Execute = nullptr;
    BML_CommandComplete Complete = nullptr;
    BML_CommandRelease Release = nullptr;
    std::unique_ptr<BML::Mod::Detail::ModSlotBase> Slot;
    BML_ModContextHandle ContextHandle = 42;
    uint64_t SlotGeneration = 0;
};

HostState g_Host;

void ReleaseHostRegistration() {
    BML_CommandRelease release = g_Host.Release;
    void *userData = g_Host.UserData;
    g_Host.Registered = false;
    g_Host.UserData = nullptr;
    g_Host.Execute = nullptr;
    g_Host.Complete = nullptr;
    g_Host.Release = nullptr;
    if (release)
        release(userData);
}

void ResetHost() {
    if (g_Host.Slot && g_Host.SlotGeneration != 0) {
        (void)g_Host.Slot->RetireAll();
        BML::Mod::Detail::ModSlotMap::Instance().Remove(g_Host.ContextHandle, g_Host.Slot.get(),
                                                        g_Host.SlotGeneration);
    }
    ReleaseHostRegistration();
    g_Host = HostState{};
    g_Host.Slot = std::make_unique<BML::Mod::Detail::ModSlotBase>();
    g_Host.Slot->OwnerId = "test.owner";
    ASSERT_EQ(BML::Mod::Detail::ModSlotMap::Instance().Insert(
                  g_Host.ContextHandle, g_Host.Slot.get(), g_Host.SlotGeneration),
              BML_OK);
}

int BML_CDECL RegisterCommand(BML_ModContextHandle ctx, const BML_CommandDefinition *definition,
                              BML_CommandHandle *outHandle) {
    if (!ctx)
        return BML_ERROR_INVALID_HANDLE;
    if (!definition || !outHandle || !definition->Name || !definition->Execute || g_Host.Registered)
        return BML_ERROR_INVALID_PARAMETER;

    g_Host.Registered = true;
    g_Host.Enabled = (definition->Flags & BML_COMMAND_DISABLED) == 0;
    g_Host.Handle = g_Host.ReturnInvalidHandle ? BML_COMMAND_INVALID_HANDLE : ++g_Host.NextHandle;
    g_Host.Name = definition->Name;
    g_Host.Alias = definition->Alias ? definition->Alias : "";
    g_Host.Description = definition->Description ? definition->Description : "";
    g_Host.Usage = definition->Usage ? definition->Usage : "";
    g_Host.Category = definition->Category ? definition->Category : "";
    g_Host.Flags = definition->Flags;
    g_Host.UserData = definition->UserData;
    g_Host.Execute = definition->Execute;
    g_Host.Complete = definition->Complete;
    g_Host.Release = definition->Release;
    *outHandle = g_Host.Handle;
    return BML_OK;
}

int BML_CDECL UnregisterCommand(BML_ModContextHandle ctx, BML_CommandHandle handle) {
    if (!ctx)
        return BML_ERROR_INVALID_HANDLE;
    if (!g_Host.Registered || handle != g_Host.Handle)
        return BML_ERROR_INVALID_HANDLE;
    if (g_Host.UnregisterStatus != BML_OK)
        return g_Host.UnregisterStatus;
    if (g_Host.DeferRelease) {
        g_Host.Registered = false;
        return BML_OK;
    }
    ReleaseHostRegistration();
    return BML_OK;
}

int BML_CDECL SetCommandEnabled(BML_ModContextHandle ctx, BML_CommandHandle handle, int enabled) {
    if (!ctx)
        return BML_ERROR_INVALID_HANDLE;
    if (!g_Host.Registered || handle != g_Host.Handle)
        return BML_ERROR_INVALID_HANDLE;
    g_Host.Enabled = enabled != 0;
    return BML_OK;
}

BML_CommandInfo MakeInfo() {
    return BML_CommandInfo{
        sizeof(BML_CommandInfo),    g_Host.Handle,
        g_Host.Name.c_str(),        g_Host.Alias.c_str(),
        g_Host.Description.c_str(), g_Host.Usage.c_str(),
        g_Host.Category.c_str(),    g_Host.Flags,
    };
}

int BML_CDECL VisitCommands(BML_CommandVisitor visitor, void *userData) {
    if (!visitor)
        return BML_ERROR_INVALID_PARAMETER;
    if (!g_Host.Registered)
        return BML_OK;
    const BML_CommandInfo info = MakeInfo();
    return visitor(userData, &info);
}

int BML_CDECL FindCommand(const char *name, BML_CommandVisitor visitor, void *userData) {
    if (!name || !visitor)
        return BML_ERROR_INVALID_PARAMETER;
    if (!g_Host.Registered || (g_Host.Name != name && g_Host.Alias != name))
        return BML_ERROR_NOT_FOUND;
    const BML_CommandInfo info = MakeInfo();
    return visitor(userData, &info);
}

int BML_CDECL ExecuteLine(const char *, int *outStatus) {
    if (!outStatus || !g_Host.Registered || !g_Host.Execute)
        return BML_ERROR_NOT_FOUND;

    BML_CommandExecute execute = g_Host.Execute;
    void *userData = g_Host.UserData;
    const BML_CommandInvocation invocation = {
        sizeof(BML_CommandInvocation),
        g_Host.Name.c_str(),
        g_Host.Alias.empty() ? g_Host.Name.c_str() : g_Host.Alias.c_str(),
        0,
        nullptr,
        nullptr,
        0,
        nullptr,
        nullptr,
    };
    *outStatus = execute(userData, &invocation);
    return BML_OK;
}

const BML_CommandInterfaceV2 CommandInterface = {
    BML_IFACE_HEADER(BML_CommandInterfaceV2, BML_COMMAND_INTERFACE_ID, BML_COMMAND_INTERFACE_MAJOR,
                     BML_COMMAND_INTERFACE_MINOR),
    &RegisterCommand,
    &UnregisterCommand,
    &SetCommandEnabled,
    &VisitCommands,
    &FindCommand,
    &ExecuteLine,
};

int BML_CDECL AddCandidate(void *context, const char *text, std::size_t length) {
    if (!context || !text)
        return BML_ERROR_INVALID_PARAMETER;
    static_cast<std::vector<std::string> *>(context)->emplace_back(text, length);
    return BML_OK;
}

BML::Context Context() {
    return BML::Mod::Detail::ContextAccess::Make(g_Host.ContextHandle, g_Host.SlotGeneration);
}

int ExecuteCommand(std::string_view line, int &out) {
    auto result = Context().Commands().Execute(line);
    out = result ? result.Value() : BML_COMMAND_STATUS_FAILURE;
    return result.Code();
}

BML_ModContextInterface ContextInterface() {
    BML_ModContextInterface api{};
    api.Header = BML_IFACE_HEADER(BML_ModContextInterface, BML_MOD_CONTEXT_INTERFACE_ID, 1, 0);
    api.GetOwner = +[](BML_ModContextHandle, BML_ModHandle *out) -> int {
        if (g_Host.ContextStatus != BML_OK)
            return g_Host.ContextStatus;
        *out = 1;
        return BML_OK;
    };
    api.ReadMod =
        +[](BML_ModContextHandle, BML_ModHandle, BML_ModVisitor visitor, void *data) -> int {
        const BML_ModDefinition definition{
            sizeof(definition), "test.owner", "Test", "1.0.0", "", "", "0.4.0", nullptr, 0, 0};
        const BML_ModInfo info{sizeof(info),         1,           BML_MOD_KIND_NATIVE,
                               BML_MOD_STATE_LOADED, &definition, ""};
        return visitor(data, &info);
    };
    api.FindMod = +[](BML_ModContextHandle, const char *, BML_ModHandle *out) -> int {
        *out = 1;
        return BML_OK;
    };
    api.VisitMods =
        +[](BML_ModContextHandle, BML_ModVisitor, void *) -> int { return BML_ERROR_UNAVAILABLE; };
    api.Log = +[](BML_ModContextHandle, uint32_t, const char *, size_t) -> int {
        return BML_ERROR_UNAVAILABLE;
    };
    api.GetDirectory = +[](BML_ModContextHandle, uint32_t, char *, size_t, size_t *) -> int {
        return BML_ERROR_UNAVAILABLE;
    };
    api.GetResourcePath = +[](BML_ModContextHandle, const char *, char *, size_t, size_t *) -> int {
        return BML_ERROR_UNAVAILABLE;
    };
    api.ReadResource = +[](BML_ModContextHandle, const char *, void *, size_t, size_t *) -> int {
        return BML_ERROR_UNAVAILABLE;
    };
    api.ResourceExists = +[](BML_ModContextHandle, const char *, uint32_t *) -> int {
        return BML_ERROR_UNAVAILABLE;
    };
    return api;
}

const auto ContextApi = ContextInterface();

} // namespace

extern "C" int BML_CDECL BML_GetInterface(const char *interfaceId, std::uint16_t majorVersion,
                                          const void **out) {
    if (!interfaceId || !out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    if (std::strcmp(interfaceId, BML_MOD_CONTEXT_INTERFACE_ID) == 0) {
        *out = &ContextApi;
        return BML_OK;
    }
    if (std::strcmp(interfaceId, BML_COMMAND_INTERFACE_ID) != 0)
        return BML_ERROR_NOT_FOUND;
    if (majorVersion != BML_COMMAND_INTERFACE_MAJOR)
        return BML_ERROR_VERSION_MISMATCH;
    *out = &CommandInterface;
    return BML_OK;
}

TEST(CommandAuthoringTest, CopiesMetadataAndFindsRegisteredCommand) {
    ResetHost();
    BML::Command::Definition definition;
    definition.Name = "inspect";
    definition.Alias = "i";
    definition.Description = "Inspect a command";
    definition.Usage = "inspect <name>";
    definition.Category = "test";
    definition.Hidden = true;

    auto reg = Context().Commands().Register(definition, [](const BML::Command::Call &) {});
    ASSERT_TRUE(reg);
    auto handle = reg.Value();

    auto found = Context().Commands().Find("i");
    ASSERT_TRUE(found);
    auto info = std::move(found).Value();
    EXPECT_EQ(info.Handle, handle.NativeHandle());
    EXPECT_EQ(info.Name, definition.Name);
    EXPECT_EQ(info.Alias, definition.Alias);
    EXPECT_EQ(info.Description, definition.Description);
    EXPECT_EQ(info.Usage, definition.Usage);
    EXPECT_EQ(info.Category, definition.Category);
    EXPECT_TRUE(info.Hidden);
    EXPECT_TRUE(info.Enabled);
}

TEST(CommandAuthoringTest, CommandSnapshotsOwnMetadataAfterUnregister) {
    ResetHost();
    BML::Command::Definition definition;
    definition.Name = "snapshot";
    definition.Description = std::string(128, 'x');
    auto handle = Context()
                      .Commands()
                      .Register(definition, [](const BML::Command::Call &) { return 0; })
                      .Value();

    auto commands = Context().Commands().List();
    ASSERT_TRUE(commands);
    ASSERT_EQ(commands.Value().size(), 1u);
    ASSERT_TRUE(handle.Unregister());
    ResetHost();
    EXPECT_EQ(commands.Value()[0].Name, "snapshot");
    EXPECT_EQ(commands.Value()[0].Description, definition.Description);
    EXPECT_TRUE(Context().Commands().List().Value().empty());
}

TEST(CommandAuthoringTest, QueriesPropagateContextFailureBeforeCallingTheCommandHost) {
    ResetHost();
    for (const int code : {BML_ERROR_WRONG_THREAD, BML_ERROR_FROZEN, BML_ERROR_ACCESS_DENIED}) {
        g_Host.ContextStatus = code;
        EXPECT_EQ(Context().Commands().Find("missing").Code(), code);
        EXPECT_EQ(Context().Commands().List().Code(), code);
        EXPECT_EQ(Context().Commands().Execute("missing").Code(), code);
    }
}

TEST(CommandAuthoringTest, SlotlessContextRejectsRegistration) {
    ResetHost();
    auto slotless = BML::Mod::Detail::ContextAccess::Make(999);
    auto res = slotless.Commands().Register("no-slot", "desc", [](const BML::Command::Call &) {});
    ASSERT_FALSE(res);
    EXPECT_EQ(res.Code(), BML_ERROR_UNAVAILABLE);
}

TEST(CommandAuthoringTest, CallbackStateLivesUntilTheHostReleasesRegistration) {
    ResetHost();
    auto marker = std::make_shared<int>(1);
    std::weak_ptr<int> lifetime = marker;
    BML::Command::Definition definition;
    definition.Name = "lifetime";
    auto handle = Context()
                      .Commands()
                      .Register(definition, [marker](const BML::Command::Call &) { return *marker; })
                      .Value();

    marker.reset();
    EXPECT_FALSE(lifetime.expired());
    EXPECT_EQ(handle.Unregister().Code(), BML_OK);
    EXPECT_TRUE(lifetime.expired());
}

TEST(CommandAuthoringTest, DistinguishesAnEmptyPipeFromNoPipeAndMapsVoidAndThrow) {
    ResetHost();
    BML::Command::Definition definition;
    definition.Name = "input";
    std::vector<bool> hasInput;
    ASSERT_TRUE(Context().Commands().Register(
        definition, [&hasInput](const BML::Command::Call &call) {
            hasInput.push_back(call.HasInput());
            EXPECT_TRUE(call.Input().empty());
            EXPECT_TRUE(call.Context().IsValid());
        }));

    const BML_CommandInvocation noPipe = {
        sizeof(BML_CommandInvocation), "input", "input", 0, nullptr, nullptr, 0, nullptr, nullptr,
    };
    const char emptyInput[] = "";
    const BML_CommandInvocation emptyPipe = {
        sizeof(BML_CommandInvocation), "input", "input", 0, nullptr, emptyInput, 0, nullptr,
        nullptr,
    };
    ASSERT_NE(g_Host.Execute, nullptr);
    EXPECT_EQ(g_Host.Execute(g_Host.UserData, &noPipe), BML_COMMAND_STATUS_SUCCESS);
    EXPECT_EQ(g_Host.Execute(g_Host.UserData, &emptyPipe), BML_COMMAND_STATUS_SUCCESS);
    ASSERT_EQ(hasInput.size(), 2u);
    EXPECT_FALSE(hasInput[0]);
    EXPECT_TRUE(hasInput[1]);

    // Exception from Execute goes through Exit B (BML_COMMAND_STATUS_FAILURE).
    ResetHost();
    ASSERT_TRUE(Context().Commands().Register("thrower", "desc", [](const BML::Command::Call &) {
        throw BML::ResultError(BML_OK);
    }));
    int status = 0;
    EXPECT_EQ(ExecuteCommand("thrower", status), BML_OK);
    EXPECT_EQ(status, BML_COMMAND_STATUS_FAILURE);
}

TEST(CommandAuthoringTest, RejectsStringsThatTheCInterfaceWouldTruncate) {
    ResetHost();
    BML::Command::Definition definition;
    definition.Name = std::string("hidden\0suffix", 13);
    auto bad = Context().Commands().Register(definition, [](const BML::Command::Call &) { return 0; });
    EXPECT_EQ(bad.Code(), BML_ERROR_INVALID_PARAMETER);
    EXPECT_FALSE(g_Host.Registered);

    definition.Name = "visible";
    ASSERT_TRUE(Context().Commands().Register(definition, [](const BML::Command::Call &) { return 0; }));

    const std::string truncatedName("visible\0suffix", 14);
    EXPECT_EQ(Context().Commands().Find(truncatedName).Code(), BML_ERROR_INVALID_PARAMETER);
    int commandStatus = 99;
    EXPECT_EQ(ExecuteCommand(truncatedName, commandStatus), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(commandStatus, BML_COMMAND_STATUS_FAILURE);
}

TEST(CommandAuthoringTest, CanCancelHandleInsideItsCallbackWithDeferredRelease) {
    ResetHost();
    g_Host.DeferRelease = true;
    BML::CommandHandle handle;
    bool validAfterCancel = true;

    handle = Context()
                 .Commands()
                 .Register("self-close", "",
                           [&handle, &validAfterCancel](const BML::Command::Call &) {
                               EXPECT_EQ(handle.Cancel().Code(), BML_OK);
                               validAfterCancel = handle.IsValid();
                               return 23;
                           })
                 .Value();

    int commandStatus = 0;
    EXPECT_EQ(ExecuteCommand("self-close", commandStatus), BML_OK);
    EXPECT_EQ(commandStatus, 23);
    EXPECT_FALSE(validAfterCancel);
    EXPECT_FALSE(g_Host.Registered);

    // Host Release was deferred while in-flight -> OnUnload retirement stays BUSY until Release fires.
    EXPECT_EQ(g_Host.Slot->RetireAll(), BML_ERROR_BUSY);
    EXPECT_FALSE(g_Host.Slot->CanDestroy());
    ReleaseHostRegistration();
    EXPECT_EQ(g_Host.Slot->RetireAll(), BML_OK);
    EXPECT_TRUE(g_Host.Slot->CanDestroy());
}

TEST(CommandAuthoringTest, ScopedHandleCancelsAndSlotRetireRetriesBusyUnregister) {
    ResetHost();
    {
        auto res = Context().Commands().Register("scoped", "", [](const BML::Command::Call &) {});
        ASSERT_TRUE(res);
        BML::Scoped<BML::CommandHandle> scoped(std::move(res).Value());
        EXPECT_TRUE(scoped);
        EXPECT_TRUE(g_Host.Registered);
    }
    EXPECT_FALSE(g_Host.Registered);

    ResetHost();
    g_Host.UnregisterStatus = BML_ERROR_BUSY;
    auto alive = std::make_shared<int>(7);
    auto reg = Context().Commands().Register(
        "retry-retire", "", [alive](const BML::Command::Call &) { return *alive; });
    ASSERT_TRUE(reg);
    alive.reset();

    EXPECT_EQ(g_Host.Slot->RetireAll(), BML_ERROR_BUSY);
    EXPECT_FALSE(g_Host.Slot->CanDestroy());
    EXPECT_TRUE(g_Host.Registered);

    g_Host.UnregisterStatus = BML_OK;
    EXPECT_EQ(g_Host.Slot->RetireAll(), BML_OK);
    EXPECT_TRUE(g_Host.Slot->CanDestroy());
    EXPECT_FALSE(g_Host.Registered);
}

TEST(CommandAuthoringTest, RejectsAProviderThatReturnsAnInvalidHandle) {
    ResetHost();
    g_Host.ReturnInvalidHandle = true;
    BML::Command::Definition definition;
    definition.Name = "invalid-handle";

    auto reg = Context().Commands().Register(definition, [](const BML::Command::Call &) { return 17; });
    EXPECT_EQ(reg.Code(), BML_ERROR_MALFORMED_MESSAGE);

    const BML_CommandInvocation invocation = {
        sizeof(BML_CommandInvocation),
        "invalid-handle",
        "invalid-handle",
        0,
        nullptr,
        nullptr,
        0,
        nullptr,
        nullptr,
    };
    ASSERT_NE(g_Host.Execute, nullptr);
    EXPECT_EQ(g_Host.Execute(g_Host.UserData, &invocation), BML_COMMAND_STATUS_FAILURE);
    ReleaseHostRegistration();
}

TEST(CommandAuthoringTest, CompletionHasDedicatedCursorContext) {
    ResetHost();
    bool called = false;
    auto reg = Context().Commands().Register(
        "open", "Open file", [](const BML::Command::Call &) { return 0; },
        [&called](const BML::Command::CompleteContext &complete) {
            called = true;
            EXPECT_EQ(complete.Name(), "open");
            EXPECT_EQ(complete.InvokedAs(), "o");
            if (complete.Args().size() != 2u)
                return BML::Result<void>::Failure(BML_ERROR_FAIL);
            EXPECT_EQ(complete.Arg(0), "folder");
            EXPECT_EQ(complete.Arg(1), "pa");
            EXPECT_EQ(complete.ActiveArgument(), 1u);
            EXPECT_EQ(complete.Prefix(), "pa");
            return complete.AddCandidate("path");
        });
    ASSERT_TRUE(reg);

    const char *arguments[] = {"folder", "pa"};
    const BML_CommandCompletionRequest request = {
        sizeof(BML_CommandCompletionRequest), "open", "o", 2, arguments, 1, arguments[1],
    };
    std::vector<std::string> candidates;
    const BML_CommandCompletion completion = {
        sizeof(BML_CommandCompletion),
        &candidates,
        &AddCandidate,
    };
    ASSERT_NE(g_Host.Complete, nullptr);
    EXPECT_EQ(g_Host.Complete(g_Host.UserData, &request, &completion), BML_OK);
    EXPECT_TRUE(called);
    ASSERT_EQ(candidates.size(), 1u);
    EXPECT_EQ(candidates.front(), "path");
}

TEST(CommandAuthoringTest, UnregisterBeforeHostExecuteSkipsCallbackAndDefersRelease) {
    ResetHost();
    g_Host.DeferRelease = true;
    auto alive = std::make_shared<int>(99);
    std::weak_ptr<int> weakAlive = alive;
    bool executed = false;

    auto reg = Context().Commands().Register("pre-cancel", "",
                                             [alive, &executed](const BML::Command::Call &) {
                                                 executed = true;
                                                 return 7;
                                             });
    ASSERT_TRUE(reg);
    alive.reset();
    EXPECT_FALSE(weakAlive.expired());

    // Simulate Unregister during OnPreCommand before host calls Execute on acquired pointer.
    EXPECT_TRUE(reg.Value().Unregister());
    EXPECT_FALSE(g_Host.Registered);
    EXPECT_FALSE(weakAlive.expired());

    const BML_CommandInvocation invocation = {
        sizeof(BML_CommandInvocation), "pre-cancel", "pre-cancel", 0, nullptr, nullptr, 0,
        nullptr,                       nullptr,
    };
    ASSERT_NE(g_Host.Execute, nullptr);
    EXPECT_EQ(g_Host.Execute(g_Host.UserData, &invocation), BML_COMMAND_STATUS_FAILURE);
    EXPECT_FALSE(executed);
    EXPECT_FALSE(weakAlive.expired());

    ReleaseHostRegistration();
    EXPECT_TRUE(weakAlive.expired());
    EXPECT_EQ(g_Host.Slot->RetireAll(), BML_OK);
    EXPECT_TRUE(g_Host.Slot->CanDestroy());
}
