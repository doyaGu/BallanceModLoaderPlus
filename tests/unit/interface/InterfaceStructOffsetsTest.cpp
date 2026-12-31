// Golden offsets for the current pre-release interface structs. Once an
// interface ships these become immutable; before then they keep accidental
// reordering visible while the interface is still being completed.
//
// Offsets are the x86 MSVC layout, the only platform the loader ships on.
#include "BML/Gameplay.h"
#include "BML/Behavior.h"
#include "BML/Command.h"
#include "BML/Imc.h"
#include "BML/Interface.h"
#include "BML/ModMenu.h"
#include "BML/Time.h"
#include "BML/Scene.h"
#include "BML/Speedrun.h"
#include "BML/UI.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include <gtest/gtest.h>

namespace {

#define EXPECT_GOLDEN_OFFSET(Interface, member, golden)                        \
    EXPECT_EQ(offsetof(Interface, member), static_cast<std::size_t>(golden))   \
        << #Interface "::" #member " moved"

// The header every interface starts with. Its layout is as frozen as the
// members that follow it.
TEST(InterfaceStructOffsets, InterfaceHeaderLayout) {
    EXPECT_GOLDEN_OFFSET(BML_InterfaceHeader, StructSize, 0);
    EXPECT_GOLDEN_OFFSET(BML_InterfaceHeader, MajorVersion, 4);
    EXPECT_GOLDEN_OFFSET(BML_InterfaceHeader, MinorVersion, 6);
    EXPECT_GOLDEN_OFFSET(BML_InterfaceHeader, InterfaceId, 8);
    EXPECT_EQ(sizeof(BML_InterfaceHeader), static_cast<std::size_t>(12));
}

// Growth rule: members may be appended (size grows, minor bumps), nothing
// earlier may move or shrink.
template <typename Interface>
void ExpectGrowthRules(const char *id, std::size_t shippedSize,
                       std::uint16_t shippedMinor, std::uint16_t currentMinor) {
    EXPECT_TRUE(std::is_standard_layout<Interface>::value) << id;
    EXPECT_GE(sizeof(Interface), shippedSize) << id << " shrank below its shipped size";
    if (sizeof(Interface) > shippedSize)
        EXPECT_GT(currentMinor, shippedMinor) << id << " grew without a minor bump";
}

TEST(InterfaceStructOffsets, TimeInterface) {
    EXPECT_GOLDEN_OFFSET(BML_TimeInterface, ReadClock, 12);
    EXPECT_GOLDEN_OFFSET(BML_TimeClock, TimeMs, 0);
    EXPECT_GOLDEN_OFFSET(BML_TimeClock, AbsoluteMs, 4);
    EXPECT_GOLDEN_OFFSET(BML_TimeClock, DeltaMs, 8);
    EXPECT_GOLDEN_OFFSET(BML_TimeClock, MainTickCount, 12);
    EXPECT_EQ(sizeof(BML_TimeClock), static_cast<std::size_t>(16));
    EXPECT_EQ(sizeof(BML_TimeInterface), static_cast<std::size_t>(16));
    ExpectGrowthRules<BML_TimeInterface>("bml.time", 16, 0, BML_TIME_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, CommandRecordsAndInterface) {
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, StructSize, 0);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, Name, 4);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, InvokedAs, 8);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, ArgumentCount, 12);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, Arguments, 16);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, Input, 20);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, InputLength, 24);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, OutputContext, 28);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, Write, 32);
    EXPECT_EQ(sizeof(BML_CommandInvocation), static_cast<std::size_t>(36));

    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, StructSize, 0);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, Name, 4);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, InvokedAs, 8);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, ArgumentCount, 12);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, Arguments, 16);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, ActiveArgument, 20);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, Prefix, 24);
    EXPECT_EQ(sizeof(BML_CommandCompletionRequest), static_cast<std::size_t>(28));

    EXPECT_GOLDEN_OFFSET(BML_CommandCompletion, StructSize, 0);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletion, Context, 4);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletion, Add, 8);
    EXPECT_EQ(sizeof(BML_CommandCompletion), static_cast<std::size_t>(12));

    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, StructSize, 0);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Name, 4);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Alias, 8);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Description, 12);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Usage, 16);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Category, 20);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Flags, 24);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, UserData, 28);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Execute, 32);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Complete, 36);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Release, 40);
    EXPECT_EQ(sizeof(BML_CommandDefinition), static_cast<std::size_t>(44));

    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, StructSize, 0);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Handle, 8);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Name, 16);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Alias, 20);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Description, 24);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Usage, 28);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Category, 32);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Flags, 36);
    EXPECT_EQ(sizeof(BML_CommandInfo), static_cast<std::size_t>(40));

    EXPECT_GOLDEN_OFFSET(BML_CommandInterface, Register, 12);
    EXPECT_GOLDEN_OFFSET(BML_CommandInterface, Unregister, 16);
    EXPECT_GOLDEN_OFFSET(BML_CommandInterface, SetEnabled, 20);
    EXPECT_GOLDEN_OFFSET(BML_CommandInterface, Visit, 24);
    EXPECT_GOLDEN_OFFSET(BML_CommandInterface, Find, 28);
    EXPECT_GOLDEN_OFFSET(BML_CommandInterface, ExecuteLine, 32);
    EXPECT_EQ(sizeof(BML_CommandInterface), static_cast<std::size_t>(36));
    ExpectGrowthRules<BML_CommandInterface>("bml.command", 36, 0,
                                            BML_COMMAND_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, BehaviorInterface) {
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, CreateBlock, 12);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, CreateGraph, 16);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, CopyDescription, 20);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, SetPolicy, 24);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, SetEntry, 28);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, SetSetting, 32);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, SetPin, 36);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, SetLocal, 40);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, SetTarget, 44);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, RefreshBlock, 48);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Validate, 52);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, IsValid, 56);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Retain, 60);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Release, 64);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Call, 68);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Start, 72);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Spawn, 76);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, ReadValue, 80);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, OutputActive, 84);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, GetOutput, 88);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, TaskState, 92);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, TaskResult, 96);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, CancelTask, 100);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, OnOutput, 104);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Unsubscribe, 108);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, InstanceRef, 112);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, LockInstance, 116);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Activate, 120);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, ActivateSceneReset, 124);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, IsActive, 128);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, CloseInstance, 132);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Port, 136);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, WriteValue, 140);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, CreateScript, 144);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, ActivateScript, 148);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, DeactivateScript, 152);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, RestartScript, 156);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, InspectScript, 160);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, CloseScript, 164);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Inspect, 168);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, InspectChild, 172);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, ReadName, 176);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Count, 180);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, At, 184);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, FindFirst, 188);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, FindUnique, 192);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, FindAll, 196);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Next, 200);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Previous, 204);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, NextLink, 208);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, PreviousLink, 212);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, FindEndOfChain, 216);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, LinkInfo, 220);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Ref, 224);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, BeginEdit, 228);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Add, 232);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, AddLocal, 236);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, AddGraphPort, 240);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Set, 244);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Flow, 248);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, BindTo, 252);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, ShareTo, 256);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Push, 260);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Disconnect, 264);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Reconnect, 268);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Insert, 272);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, RefreshNode, 276);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Hook, 280);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, HookBefore, 284);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, HookAfter, 288);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Tap, 292);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, CreateHook, 296);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, HookNode, 300);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, HookDeltaTime, 304);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, HookInputActive, 308);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, HookIsSkipped, 312);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Skip, 316);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, ActivateOutput, 320);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, ActivateAllOutputs, 324);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Commit, 328);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Resolve, 332);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, SetEnabled, 336);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, Replace, 340);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, ClosePatch, 344);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterface, DataSource, 348);
    ExpectGrowthRules<BML_BehaviorInterface>("bml.behavior", 352, 0, BML_BEHAVIOR_INTERFACE_MINOR);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorContextInterface, Acquire, 12);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorContextInterface, Reference, 16);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorContextInterface, Resolve, 20);
    EXPECT_EQ(sizeof(BML_BehaviorContextInterface), 24u);
}

TEST(InterfaceStructOffsets, SceneInterface) {
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, ReadObject, 12);
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, ReadEntityTransform, 16);
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, FindObject, 20);
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, FindObjectOfClass, 24);
    ExpectGrowthRules<BML_SceneInterface>("bml.scene", 28, 0, BML_SCENE_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, GameplayInterface) {
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadLevel, 12);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadEnergy, 16);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadCatalogCount, 20);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadCatalogEntry, 24);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadCheckpointCount, 28);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadCheckpoint, 32);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadResetpointCount, 36);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadResetpoint, 40);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadHighScore, 44);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadCheatEnabled, 48);
    EXPECT_EQ(sizeof(BML_GameplayInterface), static_cast<std::size_t>(52));
    ExpectGrowthRules<BML_GameplayInterface>("bml.gameplay", 44, 0, BML_GAMEPLAY_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, UIInterface) {
    EXPECT_GOLDEN_OFFSET(BML_UIInterface, ReadHUDState, 12);
    EXPECT_GOLDEN_OFFSET(BML_UIInterface, AddMessage, 16);
    EXPECT_GOLDEN_OFFSET(BML_UIInterface, ClearMessages, 20);
    EXPECT_GOLDEN_OFFSET(BML_UIInterface, OpenModsMenu, 24);
    EXPECT_GOLDEN_OFFSET(BML_UIInterface, CloseModsMenu, 28);
    EXPECT_GOLDEN_OFFSET(BML_UIInterface, OpenMapMenu, 32);
    EXPECT_GOLDEN_OFFSET(BML_UIInterface, CloseMapMenu, 36);
    EXPECT_GOLDEN_OFFSET(BML_UIInterface, SetHUDMode, 40);
    EXPECT_GOLDEN_OFFSET(BML_UIInterface, ShowTitle, 44);
    EXPECT_GOLDEN_OFFSET(BML_UIInterface, ShowFPS, 48);
    ExpectGrowthRules<BML_UIInterface>("bml.ui", 52, 0, BML_UI_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, ModMenuPageAndInterface) {
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPageFrame, StructSize, 0);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPageFrame, Action, 4);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPageFrame, TargetPageId, 8);
    EXPECT_EQ(sizeof(BML_ModMenuPageFrame), static_cast<std::size_t>(264));

    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, StructSize, 0);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Id, 4);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Label, 8);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Description, 12);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, UserData, 16);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Draw, 20);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Enter, 24);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Leave, 28);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Release, 32);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Flags, 36);
    EXPECT_EQ(sizeof(BML_ModMenuPage), static_cast<std::size_t>(40));

    EXPECT_GOLDEN_OFFSET(BML_ModMenuInterface, RegisterPage, 12);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuInterface, UnregisterPage, 16);
    ExpectGrowthRules<BML_ModMenuInterface>("bml.mod-menu", 20, 0,
                                            BML_MOD_MENU_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, SpeedrunInterface) {
    EXPECT_GOLDEN_OFFSET(BML_SpeedrunInterface, ReadTimerState, 12);
    EXPECT_GOLDEN_OFFSET(BML_SpeedrunInterface, SetTimerVisible, 16);
    EXPECT_GOLDEN_OFFSET(BML_SpeedrunInterface, StartTimer, 20);
    EXPECT_GOLDEN_OFFSET(BML_SpeedrunInterface, PauseTimer, 24);
    EXPECT_GOLDEN_OFFSET(BML_SpeedrunInterface, ResetTimer, 28);
    ExpectGrowthRules<BML_SpeedrunInterface>("bml.speedrun", 32, 0, BML_SPEEDRUN_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, ImcInterface) {
    EXPECT_GOLDEN_OFFSET(BML_Imc, OpenClient, 12);
    EXPECT_GOLDEN_OFFSET(BML_Imc, CloseClient, 16);
    EXPECT_GOLDEN_OFFSET(BML_Imc, GetRpcId, 20);
    EXPECT_GOLDEN_OFFSET(BML_Imc, GetTopicId, 24);
    EXPECT_GOLDEN_OFFSET(BML_Imc, GetPayloadTypeId, 28);
    EXPECT_GOLDEN_OFFSET(BML_Imc, IsRpcAvailable, 32);
    EXPECT_GOLDEN_OFFSET(BML_Imc, RegisterRpc, 36);
    EXPECT_GOLDEN_OFFSET(BML_Imc, UnregisterRpc, 40);
    EXPECT_GOLDEN_OFFSET(BML_Imc, CallRpc, 44);
    EXPECT_GOLDEN_OFFSET(BML_Imc, ResponseReserve, 48);
    EXPECT_GOLDEN_OFFSET(BML_Imc, ResponseCommit, 52);
    EXPECT_GOLDEN_OFFSET(BML_Imc, ResponseWrite, 56);
    EXPECT_GOLDEN_OFFSET(BML_Imc, FutureGetState, 60);
    EXPECT_GOLDEN_OFFSET(BML_Imc, FutureAwait, 64);
    EXPECT_GOLDEN_OFFSET(BML_Imc, FutureCancel, 68);
    EXPECT_GOLDEN_OFFSET(BML_Imc, FutureGetResult, 72);
    EXPECT_GOLDEN_OFFSET(BML_Imc, FutureGetError, 76);
    EXPECT_GOLDEN_OFFSET(BML_Imc, FutureOnComplete, 80);
    EXPECT_GOLDEN_OFFSET(BML_Imc, FutureRelease, 84);
    EXPECT_GOLDEN_OFFSET(BML_Imc, Subscribe, 88);
    EXPECT_GOLDEN_OFFSET(BML_Imc, Unsubscribe, 92);
    EXPECT_GOLDEN_OFFSET(BML_Imc, GetSubscriptionDroppedCount, 96);
    EXPECT_GOLDEN_OFFSET(BML_Imc, Publish, 100);
    EXPECT_GOLDEN_OFFSET(BML_Imc, GetTopicSubscriberCount, 104);
    EXPECT_GOLDEN_OFFSET(BML_Imc, GetStats, 108);
    ExpectGrowthRules<BML_Imc>("bml.imc", 112, 0, BML_IMC_INTERFACE_MINOR);
}

} // namespace
