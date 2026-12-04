// Golden offsets for the current pre-release interface structs. Once an
// interface ships these become immutable; before then they keep accidental
// reordering visible while the interface is still being completed.
//
// Keep independent goldens for the Windows x86 ABI and the 64-bit SDL ABIs.
// Fixed-width payload records retain their layout on both word sizes.
#include "BML/Gameplay.h"
#include "BML/Behavior.h"
#include "BML/Command.h"
#include "BML/DataShare.h"
#include "BML/Events.h"
#include "BML/Engine.h"
#include "BML/Interface.h"
#include "BML/Mod.h"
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

constexpr std::size_t AbiSize(std::size_t x86, std::size_t wide) {
    static_assert(sizeof(void *) == 4 || sizeof(void *) == 8);
    return sizeof(void *) == 8 ? wide : x86;
}

#define EXPECT_GOLDEN_OFFSET(Interface, member, x86, wide)                     \
    EXPECT_EQ(offsetof(Interface, member), AbiSize(x86, wide))                 \
        << #Interface "::" #member " moved"

// The header every interface starts with. Its layout is as frozen as the
// members that follow it.
TEST(InterfaceStructOffsets, InterfaceHeaderLayout) {
    EXPECT_GOLDEN_OFFSET(BML_InterfaceHeader, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_InterfaceHeader, MajorVersion, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_InterfaceHeader, MinorVersion, 6, 10);
    EXPECT_GOLDEN_OFFSET(BML_InterfaceHeader, InterfaceId, 8, 16);
    EXPECT_EQ(sizeof(BML_InterfaceHeader), AbiSize(12, 24));
}

// Growth rule: members may be appended (size grows, minor bumps), nothing
// earlier may move or shrink.
template <typename Interface>
void ExpectGrowthRules(const char *id, std::size_t shippedSize32, std::size_t shippedSize64,
                       std::uint16_t shippedMinor, std::uint16_t currentMinor) {
    const std::size_t shippedSize = AbiSize(shippedSize32, shippedSize64);
    EXPECT_TRUE(std::is_standard_layout<Interface>::value) << id;
    EXPECT_GE(sizeof(Interface), shippedSize) << id << " shrank below its shipped size";
    if (sizeof(Interface) > shippedSize)
        EXPECT_GT(currentMinor, shippedMinor) << id << " grew without a minor bump";
}

TEST(InterfaceStructOffsets, EngineInterface) {
    EXPECT_GOLDEN_OFFSET(BML_EngineInterface, BorrowContext, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_EngineInterface, ReferenceObject, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_EngineInterface, BorrowObject, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_EngineInterface, SetCameraFovOverride, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_EngineInterface, ClearCameraFovOverride, 28, 56);
    EXPECT_EQ(BML_ENGINE_INTERFACE_1_0_SIZE, AbiSize(24, 48));
    EXPECT_EQ(BML_ENGINE_INTERFACE_1_1_SIZE, AbiSize(32, 64));
    ExpectGrowthRules<BML_EngineInterface>("bml.engine", 24, 48, 0, BML_ENGINE_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, TimeInterface) {
    EXPECT_GOLDEN_OFFSET(BML_TimeInterface, ReadClock, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_TimeClock, TimeMs, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_TimeClock, AbsoluteMs, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_TimeClock, DeltaMs, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_TimeClock, MainTickCount, 12, 12);
    EXPECT_EQ(sizeof(BML_TimeClock), AbiSize(16, 16));
    EXPECT_EQ(sizeof(BML_TimeInterface), AbiSize(16, 32));
    ExpectGrowthRules<BML_TimeInterface>("bml.time", 16, 32, 0, BML_TIME_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, CommandRecordsAndInterface) {
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, Name, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, InvokedAs, 8, 16);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, ArgumentCount, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, Arguments, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, Input, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, InputLength, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, OutputContext, 28, 56);
    EXPECT_GOLDEN_OFFSET(BML_CommandInvocation, Write, 32, 64);
    EXPECT_EQ(sizeof(BML_CommandInvocation), AbiSize(36, 72));

    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, Name, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, InvokedAs, 8, 16);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, ArgumentCount, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, Arguments, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, ActiveArgument, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletionRequest, Prefix, 24, 48);
    EXPECT_EQ(sizeof(BML_CommandCompletionRequest), AbiSize(28, 56));

    EXPECT_GOLDEN_OFFSET(BML_CommandCompletion, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletion, Context, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_CommandCompletion, Add, 8, 16);
    EXPECT_EQ(sizeof(BML_CommandCompletion), AbiSize(12, 24));

    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Name, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Alias, 8, 16);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Description, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Usage, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Category, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Flags, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, UserData, 28, 56);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Execute, 32, 64);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Complete, 36, 72);
    EXPECT_GOLDEN_OFFSET(BML_CommandDefinition, Release, 40, 80);
    EXPECT_EQ(sizeof(BML_CommandDefinition), AbiSize(44, 88));

    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Handle, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Name, 16, 16);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Alias, 20, 24);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Description, 24, 32);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Usage, 28, 40);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Category, 32, 48);
    EXPECT_GOLDEN_OFFSET(BML_CommandInfo, Flags, 36, 56);
    EXPECT_EQ(sizeof(BML_CommandInfo), AbiSize(40, 64));

    EXPECT_GOLDEN_OFFSET(BML_CommandInterfaceV2, Register, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_CommandInterfaceV2, Unregister, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_CommandInterfaceV2, SetEnabled, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_CommandInterfaceV2, Visit, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_CommandInterfaceV2, Find, 28, 56);
    EXPECT_GOLDEN_OFFSET(BML_CommandInterfaceV2, ExecuteLine, 32, 64);
    EXPECT_EQ(sizeof(BML_CommandInterfaceV2), AbiSize(36, 72));
    ExpectGrowthRules<BML_CommandInterfaceV2>("bml.command.v2", 36, 72, 0,
                                            BML_COMMAND_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, BehaviorInterface) {
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, OpenSession, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, CloseSession, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, Call, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, Start, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, Spawn, 28, 56);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, Continue, 32, 64);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, Pulse, 36, 72);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadRun, 40, 80);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, TakeFrames, 44, 88);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, CloseRun, 48, 96);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, FindPrototypes, 52, 104);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadDeclaredLayout, 56, 112);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadLiveLayout, 60, 120);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, Inspect, 64, 128);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadNodeLayout, 68, 136);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadValue, 72, 144);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, Watch, 76, 152);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, CloseWatch, 80, 160);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, SubmitPlan, 84, 168);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadPlan, 88, 176);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ClosePlan, 92, 184);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, InspectRun, 96, 192);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, Set, 100, 200);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, Bind, 104, 208);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, Configure, 108, 216);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ApplyPatch, 112, 224);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadPatch, 116, 232);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ClosePatch, 120, 240);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadWatch, 124, 248);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, Reference, 128, 256);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ResolvePatchNode, 132, 264);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, AttachBlock, 136, 272);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, CreateScript, 140, 280);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadScript, 144, 288);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, SetScriptActive, 148, 296);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, CloseScript, 152, 304);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, SetPatchActive, 156, 312);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReplacePatch, 160, 320);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, SetPlanActive, 164, 328);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReplacePlan, 168, 336);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadPatchFailures, 172, 344);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadPlanFailures, 176, 352);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadPlanInstances, 180, 360);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ResolvePlanInstanceNode, 184, 368);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadPatchValue, 188, 376);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, WritePatchValue, 192, 384);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadPlanInstanceValue, 196, 392);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, WritePlanInstanceValue, 200, 400);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ValidateBlock, 204, 408);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, AttachHook, 208, 416);
    ExpectGrowthRules<BML_BehaviorInterfaceV2>("bml.behavior.v2", 264, 528, 0,
                                             BML_BEHAVIOR_INTERFACE_MINOR);
    EXPECT_EQ(BML_BEHAVIOR_INTERFACE_MAJOR, 2u);
    EXPECT_EQ(BML_BEHAVIOR_INTERFACE_MINOR, 1u);
    EXPECT_EQ(BML_BEHAVIOR_INTERFACE_1_0_SIZE, AbiSize(212, 424));
    EXPECT_EQ(BML_BEHAVIOR_INTERFACE_2_0_SIZE, AbiSize(264, 528));
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, SubmitEdit, 212, 424);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadSubmission, 216, 432);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, CloseSubmission, 220, 440);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, FindInstallation, 224, 448);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadInstallationValue, 228, 456);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, WriteInstallationValue, 232, 464);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, SetSubmissionInput, 236, 472);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, SetSubmissionInputs, 240, 480);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, SetSubmissionEnabled, 244, 488);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReplaceSubmission, 248, 496);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ListInstallations, 252, 504);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ResolveInstallationNode, 256, 512);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadSubmissionBindings, 260, 520);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadNodeState, 264, 528);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ActivateNode, 268, 536);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, ReadSlotValue, 272, 544);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorInterfaceV2, WriteSlotValue, 276, 552);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorSubmissionInfo, RequestedEnabled, 600, 600);
    EXPECT_EQ(sizeof(BML_BehaviorInterfaceV2), AbiSize(280, 560));
}

TEST(InterfaceStructOffsets, BehaviorWireRecords) {
    EXPECT_GOLDEN_OFFSET(BML_BehaviorStatus, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorStatus, Error, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorStatus, Phase, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorStatus, CkError, 12, 12);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorStatus, NativeResult, 16, 16);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorStatus, Prototype, 20, 20);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorStatus, Type, 28, 28);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorStatus, MessageLength, 36, 36);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorStatus, Message, 40, 40);
    EXPECT_EQ(sizeof(BML_BehaviorStatus), AbiSize(296, 296));

    EXPECT_GOLDEN_OFFSET(BML_BehaviorFailures, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorFailures, Apply, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorFailures, Restore, 300, 300);
    EXPECT_EQ(sizeof(BML_BehaviorFailures), AbiSize(596, 596));

    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, Sequence, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, Frame, 16, 16);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, NativeResult, 24, 24);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, Continuation, 28, 28);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, Error, 32, 32);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, OutOffset, 36, 36);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, OutCount, 40, 40);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, PoutOffset, 44, 44);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, PoutCount, 48, 48);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, DiagnosticOffset, 52, 52);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorRunFrame, DiagnosticCount, 56, 56);
    EXPECT_EQ(sizeof(BML_BehaviorRunFrame), AbiSize(64, 64));

    EXPECT_GOLDEN_OFFSET(BML_BehaviorPoutRecord, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPoutRecord, Index, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPoutRecord, Occurrence, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPoutRecord, Type, 12, 12);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPoutRecord, Kind, 20, 20);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPoutRecord, NameOffset, 24, 24);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPoutRecord, NameLength, 28, 28);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPoutRecord, ValueOffset, 32, 32);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPoutRecord, ValueSize, 36, 36);
    EXPECT_EQ(sizeof(BML_BehaviorPoutRecord), AbiSize(40, 40));

    EXPECT_GOLDEN_OFFSET(BML_BehaviorGraphValue, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorGraphValue, State, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorGraphValue, Relation, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorGraphValue, Type, 12, 12);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorGraphValue, Kind, 20, 20);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorGraphValue, ValueOffset, 24, 24);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorGraphValue, ValueSize, 28, 28);
    EXPECT_EQ(sizeof(BML_BehaviorGraphValue), AbiSize(32, 32));
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeRef, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeRef, Graph, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeRef, Handle, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeRef, Binding, 16, 16);
    EXPECT_EQ(sizeof(BML_BehaviorNodeRef), AbiSize(24, 24));
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPlanInstance, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPlanInstance, Rule, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPlanInstance, PlanRevision, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPlanInstance, Binding, 16, 16);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPlanInstance, World, 24, 24);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPlanInstance, Revision, 32, 32);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPlanInstance, Identity, 40, 40);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorPlanInstance, Script, 48, 48);
    EXPECT_EQ(sizeof(BML_BehaviorPlanInstance), AbiSize(64, 64));
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptSpec, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptSpec, Owner, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptSpec, Name, 16, 16);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptSpec, Priority, 24, 32);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptSpec, Program, 28, 40);
    EXPECT_EQ(sizeof(BML_BehaviorScriptSpec), AbiSize(104, 192));
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptInfo, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptInfo, State, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptInfo, Active, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptInfo, RequestedActive, 12, 12);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptInfo, Root, 16, 16);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptInfo, Owner, 28, 28);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptInfo, Scene, 40, 40);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptInfo, Priority, 52, 52);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorScriptInfo, Status, 56, 56);
    EXPECT_EQ(sizeof(BML_BehaviorScriptInfo), AbiSize(352, 352));
    EXPECT_GOLDEN_OFFSET(BML_BehaviorWatchInfo, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorWatchInfo, State, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorWatchInfo, Diagnostic, 8, 8);
    EXPECT_EQ(sizeof(BML_BehaviorWatchInfo), AbiSize(304, 304));
    EXPECT_GOLDEN_OFFSET(BML_BehaviorHookBlock, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorHookBlock, Inputs, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorHookBlock, Outputs, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorHookBlock, Flags, 12, 12);
    EXPECT_EQ(sizeof(BML_BehaviorHookBlock), AbiSize(16, 16));

    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeState, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeState, Active, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeState, InputCount, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeState, OutputCount, 12, 12);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeState, ActiveInputsMask, 16, 16);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeState, ActiveOutputsMask, 24, 24);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeState, LayoutGeneration, 32, 32);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeState, QuerySlotActive, 40, 40);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorNodeState, Reserved, 44, 44);
    EXPECT_EQ(sizeof(BML_BehaviorNodeState), AbiSize(48, 48));

    EXPECT_GOLDEN_OFFSET(BML_BehaviorActivateRequest, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorActivateRequest, Node, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorActivateRequest, LayoutGeneration, 16, 16);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorActivateRequest, InputIndex, 24, 24);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorActivateRequest, Flags, 28, 28);
    EXPECT_EQ(sizeof(BML_BehaviorActivateRequest), AbiSize(32, 32));

    EXPECT_GOLDEN_OFFSET(BML_BehaviorSlotTarget, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorSlotTarget, Node, 4, 4);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorSlotTarget, LayoutGeneration, 16, 16);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorSlotTarget, SlotKind, 24, 24);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorSlotTarget, SourceMode, 28, 28);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorSlotTarget, DestinationIndex, 32, 32);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorSlotTarget, Flags, 36, 36);
    EXPECT_GOLDEN_OFFSET(BML_BehaviorSlotTarget, Slot, 40, 40);
    EXPECT_EQ(sizeof(BML_BehaviorSlotTarget), AbiSize(64, 72));
    EXPECT_EQ(BML_BEHAVIOR_VALUE_ALIGNMENT, 4u);
}

TEST(InterfaceStructOffsets, SceneInterface) {
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, ReadObject, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, ReadEntityTransform, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, FindObject, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, FindObjectOfClass, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, SetIC, 28, 56);
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, RestoreIC, 32, 64);
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, Show, 36, 72);
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, SkipNextRender, 40, 80);
    EXPECT_GOLDEN_OFFSET(BML_SceneInterface, SetWidescreenAdjustment, 44, 88);
    EXPECT_EQ(sizeof(BML_SceneInterface), AbiSize(48, 96));
    ExpectGrowthRules<BML_SceneInterface>("bml.scene", 28, 56, 0, BML_SCENE_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, GameplayInterface) {
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadLevel, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadEnergy, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadCatalogCount, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadCatalogEntry, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadCheckpointCount, 28, 56);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadCheckpoint, 32, 64);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadResetpointCount, 36, 72);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadResetpoint, 40, 80);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadHighScore, 44, 88);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadCheatEnabled, 48, 96);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, RegisterBallType, 52, 104);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, RegisterFloorType, 56, 112);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, RegisterModulBall, 60, 120);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, RegisterModulConvex, 64, 128);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, RegisterTrafo, 68, 136);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, RegisterModul, 72, 144);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ReadState, 76, 152);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, EnableCheat, 80, 160);
    EXPECT_GOLDEN_OFFSET(BML_GameplayInterface, ExitGame, 84, 168);
    EXPECT_EQ(sizeof(BML_GameplayInterface), AbiSize(88, 176));
    ExpectGrowthRules<BML_GameplayInterface>("bml.gameplay", 44, 88, 0, BML_GAMEPLAY_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, UIInterface) {
    EXPECT_GOLDEN_OFFSET(BML_UIHUDState, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_UIHUDState, ConfiguredMode, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_UIHUDState, EffectiveMode, 8, 12);
    EXPECT_EQ(sizeof(BML_UIHUDState), AbiSize(12, 16));

    EXPECT_GOLDEN_OFFSET(BML_UIInputCapture, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_UIInputCapture, WantCaptureMouse, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_UIInputCapture, WantCaptureKeyboard, 8, 12);
    EXPECT_EQ(sizeof(BML_UIInputCapture), AbiSize(12, 16));

    EXPECT_GOLDEN_OFFSET(BML_UIInterfaceV2, ReadHUDState, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_UIInterfaceV2, AddMessage, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_UIInterfaceV2, ClearMessages, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_UIInterfaceV2, SetHUDMode, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_UIInterfaceV2, SetHUDElementOverride, 28, 56);
    EXPECT_GOLDEN_OFFSET(BML_UIInterfaceV2, ClearHUDElementOverride, 32, 64);
    EXPECT_GOLDEN_OFFSET(BML_UIInterfaceV2, ClearAllHUDOverrides, 36, 72);
    EXPECT_GOLDEN_OFFSET(BML_UIInterfaceV2, ReadInputCapture, 40, 80);
    EXPECT_EQ(sizeof(BML_UIInterfaceV2), AbiSize(44, 88));
    ExpectGrowthRules<BML_UIInterfaceV2>("bml.ui.v2", 44, 88, 0, BML_UI_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, ModMenuPageAndInterface) {
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPageFrame, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPageFrame, Action, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPageFrame, TargetPageId, 8, 12);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPageFrame, UiFrame, 264, 272);
    EXPECT_EQ(sizeof(BML_ModMenuPageFrame), AbiSize(272, 280));

    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Id, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Label, 8, 16);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Description, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, UserData, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Draw, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Enter, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Leave, 28, 56);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Release, 32, 64);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuPage, Flags, 36, 72);
    EXPECT_EQ(sizeof(BML_ModMenuPage), AbiSize(40, 80));

    EXPECT_GOLDEN_OFFSET(BML_ModMenuInterfaceV2, RegisterPage, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuInterfaceV2, UnregisterPage, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuInterfaceV2, OpenModsMenu, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuInterfaceV2, CloseModsMenu, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuInterfaceV2, OpenMapMenu, 28, 56);
    EXPECT_GOLDEN_OFFSET(BML_ModMenuInterfaceV2, CloseMapMenu, 32, 64);
    EXPECT_EQ(sizeof(BML_ModMenuInterfaceV2), AbiSize(36, 72));
    ExpectGrowthRules<BML_ModMenuInterfaceV2>("bml.mod-menu.v2", 20, 40, 0,
                                            BML_MOD_MENU_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, SpeedrunInterface) {
    EXPECT_GOLDEN_OFFSET(BML_SpeedrunInterfaceV2, ReadTimerState, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_SpeedrunInterfaceV2, SetTimerVisible, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_SpeedrunInterfaceV2, ClearTimerVisibleOverride, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_SpeedrunInterfaceV2, StartTimer, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_SpeedrunInterfaceV2, PauseTimer, 28, 56);
    EXPECT_GOLDEN_OFFSET(BML_SpeedrunInterfaceV2, ResetTimer, 32, 64);
    EXPECT_EQ(sizeof(BML_SpeedrunInterfaceV2), AbiSize(36, 72));
    ExpectGrowthRules<BML_SpeedrunInterfaceV2>("bml.speedrun.v2", 36, 72, 0, BML_SPEEDRUN_INTERFACE_MINOR);
}

TEST(InterfaceStructOffsets, DataShareWatchRecords) {
    EXPECT_TRUE(std::is_standard_layout<BML_DataShareEvent>::value);
    EXPECT_GOLDEN_OFFSET(BML_DataShareEvent, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_DataShareEvent, Key, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_DataShareEvent, Version, 8, 16);
    EXPECT_GOLDEN_OFFSET(BML_DataShareEvent, Data, 16, 24);
    EXPECT_GOLDEN_OFFSET(BML_DataShareEvent, DataSize, 20, 32);
    EXPECT_GOLDEN_OFFSET(BML_DataShareEvent, Kind, 24, 40);
    EXPECT_GOLDEN_OFFSET(BML_DataShareEvent, Flags, 28, 44);
    EXPECT_EQ(sizeof(BML_DataShareEvent), AbiSize(32, 48));

    EXPECT_TRUE(std::is_standard_layout<BML_DataShareWatchDesc>::value);
    EXPECT_GOLDEN_OFFSET(BML_DataShareWatchDesc, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_DataShareWatchDesc, Key, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_DataShareWatchDesc, Mode, 8, 16);
    EXPECT_GOLDEN_OFFSET(BML_DataShareWatchDesc, Execution, 12, 20);
    EXPECT_GOLDEN_OFFSET(BML_DataShareWatchDesc, Flags, 16, 24);
    EXPECT_GOLDEN_OFFSET(BML_DataShareWatchDesc, Reserved, 20, 28);
    EXPECT_GOLDEN_OFFSET(BML_DataShareWatchDesc, Callback, 24, 32);
    EXPECT_GOLDEN_OFFSET(BML_DataShareWatchDesc, Release, 28, 40);
    EXPECT_GOLDEN_OFFSET(BML_DataShareWatchDesc, UserData, 32, 48);
    EXPECT_EQ(sizeof(BML_DataShareWatchDesc), AbiSize(36, 56));
}

TEST(InterfaceStructOffsets, EventRecordsAndInterface) {
    EXPECT_TRUE(std::is_standard_layout<BML_ModCallbacksV2>::value);
    EXPECT_GOLDEN_OFFSET(BML_ModCallbacksV2, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_ModCallbacksV2, OnLoad, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_ModCallbacksV2, OnUnload, 8, 16);
    EXPECT_GOLDEN_OFFSET(BML_ModCallbacksV2, OnProcess, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_ModCallbacksV2, OnRender, 16, 32);
    EXPECT_EQ(sizeof(BML_ModCallbacksV2), AbiSize(20, 40));

    EXPECT_TRUE(std::is_standard_layout<BML_GameEventPayload>::value);
    EXPECT_GOLDEN_OFFSET(BML_GameEventPayload, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_GameEventPayload, Event, 4, 8);
    EXPECT_EQ(sizeof(BML_GameEventPayload), AbiSize(8, 16));

    EXPECT_GOLDEN_OFFSET(BML_GameEventSubscription, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_GameEventSubscription, Event, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_GameEventSubscription, Callback, 8, 16);
    EXPECT_GOLDEN_OFFSET(BML_GameEventSubscription, UserData, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_GameEventSubscription, Release, 16, 32);
    EXPECT_EQ(sizeof(BML_GameEventSubscription), AbiSize(20, 40));

    EXPECT_GOLDEN_OFFSET(BML_CheatEventSubscription, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_CheatEventSubscription, Callback, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_CheatEventSubscription, UserData, 8, 16);
    EXPECT_GOLDEN_OFFSET(BML_CheatEventSubscription, Release, 12, 24);
    EXPECT_EQ(sizeof(BML_CheatEventSubscription), AbiSize(16, 32));
    EXPECT_EQ(sizeof(BML_LoadObjectEventSubscription), AbiSize(16, 32));
    EXPECT_EQ(sizeof(BML_LoadScriptEventSubscription), AbiSize(16, 32));
    EXPECT_EQ(sizeof(BML_PhysicalizeEventSubscription), AbiSize(16, 32));
    EXPECT_EQ(sizeof(BML_ObjectEventSubscription), AbiSize(16, 32));

    EXPECT_GOLDEN_OFFSET(BML_CommandEventSubscription, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_CommandEventSubscription, Phase, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_CommandEventSubscription, Callback, 8, 16);
    EXPECT_GOLDEN_OFFSET(BML_CommandEventSubscription, UserData, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_CommandEventSubscription, Release, 16, 32);
    EXPECT_EQ(sizeof(BML_CommandEventSubscription), AbiSize(20, 40));

    EXPECT_GOLDEN_OFFSET(BML_ConfigEventSubscription, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_ConfigEventSubscription, Category, 4, 8);
    EXPECT_GOLDEN_OFFSET(BML_ConfigEventSubscription, Key, 8, 16);
    EXPECT_GOLDEN_OFFSET(BML_ConfigEventSubscription, Callback, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_ConfigEventSubscription, UserData, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_ConfigEventSubscription, Release, 20, 40);
    EXPECT_EQ(sizeof(BML_ConfigEventSubscription), AbiSize(24, 48));

    EXPECT_GOLDEN_OFFSET(BML_GUIEvent, StructSize, 0, 0);
    EXPECT_GOLDEN_OFFSET(BML_GUIEvent, Frame, 8, 8);
    EXPECT_GOLDEN_OFFSET(BML_GUIEvent, FrameSequence, 16, 16);
    EXPECT_GOLDEN_OFFSET(BML_GUIEvent, ViewportPos, 24, 24);
    EXPECT_GOLDEN_OFFSET(BML_GUIEvent, ViewportSize, 32, 32);
    EXPECT_GOLDEN_OFFSET(BML_GUIEvent, WantCaptureMouse, 40, 40);
    EXPECT_GOLDEN_OFFSET(BML_GUIEvent, WantCaptureKeyboard, 44, 44);
    EXPECT_EQ(sizeof(BML_GUIEvent), AbiSize(48, 48));

    EXPECT_GOLDEN_OFFSET(BML_EventInterface, SubscribeGame, 12, 24);
    EXPECT_GOLDEN_OFFSET(BML_EventInterface, SubscribeCheat, 16, 32);
    EXPECT_GOLDEN_OFFSET(BML_EventInterface, SubscribeLoadObject, 20, 40);
    EXPECT_GOLDEN_OFFSET(BML_EventInterface, SubscribeLoadScript, 24, 48);
    EXPECT_GOLDEN_OFFSET(BML_EventInterface, SubscribeCommand, 28, 56);
    EXPECT_GOLDEN_OFFSET(BML_EventInterface, SubscribeConfig, 32, 64);
    EXPECT_GOLDEN_OFFSET(BML_EventInterface, SubscribePhysicalize, 36, 72);
    EXPECT_GOLDEN_OFFSET(BML_EventInterface, SubscribeUnphysicalize, 40, 80);
    EXPECT_GOLDEN_OFFSET(BML_EventInterface, Unsubscribe, 44, 88);
    EXPECT_GOLDEN_OFFSET(BML_EventInterface, SubscribeGUI, 48, 96);
    EXPECT_EQ(sizeof(BML_EventInterface), AbiSize(52, 104));
    ExpectGrowthRules<BML_EventInterface>("bml.event", 48, 96, 0, BML_EVENT_INTERFACE_MINOR);
}

} // namespace
