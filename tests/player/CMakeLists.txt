include("${PROJECT_SOURCE_DIR}/cmake/BMLMod.cmake")
set(BML_IMC_CODEGEN "${PROJECT_SOURCE_DIR}/tools/imc_codegen.py")
include("${PROJECT_SOURCE_DIR}/cmake/BMLImc.cmake")

add_test(
        NAME PlayerModsStagingTest
        COMMAND pwsh -NoLogo -NoProfile -File
                "${CMAKE_CURRENT_SOURCE_DIR}/PlayerModsStagingTest.ps1"
                -SourceRoot "${PROJECT_SOURCE_DIR}"
)
set_tests_properties(PlayerModsStagingTest PROPERTIES LABELS integration)

add_library(BehaviorLifecycleFixture SHARED
        BehaviorLifecycleFixture.cpp
        BehaviorLifecycleFixtureApi.h
)
target_compile_features(BehaviorLifecycleFixture PRIVATE cxx_std_20)
target_include_directories(BehaviorLifecycleFixture PRIVATE
        ${VIRTOOLS_SDK_INCLUDE_DIR}
)
target_link_libraries(BehaviorLifecycleFixture PRIVATE
        VirtoolsSDK::CK2
        VirtoolsSDK::VxMath
)
set_target_properties(BehaviorLifecycleFixture PROPERTIES
        PREFIX ""
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        FOLDER "Tests/Player"
)

add_library(BehaviorTransportFixture SHARED
        BehaviorTransportFixture.cpp
        BehaviorTransportFixtureApi.h
)
target_compile_features(BehaviorTransportFixture PRIVATE cxx_std_20)
target_include_directories(BehaviorTransportFixture PRIVATE
        ${VIRTOOLS_SDK_INCLUDE_DIR}
)
target_link_libraries(BehaviorTransportFixture PRIVATE
        VirtoolsSDK::CK2
        VirtoolsSDK::VxMath
)
set_target_properties(BehaviorTransportFixture PROPERTIES
        PREFIX ""
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        FOLDER "Tests/Player"
)

if (NOT TARGET BML::BML)
    add_library(BML::BML ALIAS BML)
endif ()

# One Mod drives the shipped Player flow; every subject under test is a probe
# Mod that publishes a single verdict through the exported probe entry points.
# Installing a probe is all it takes to include it in a run.
set(BML_PLAYER_PROBE_SOURCES
        PlayerProbe.cpp
        PlayerProbe.h
        PlayerProbeApi.h
)

function(bml_add_player_test target)
    bml_add_mod(${target} ${ARGN})
    set_target_properties(${target} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
            FOLDER "Tests/Player"
    )
endfunction()

# Menu -> Level_01 -> tutorial exit -> screenshot -> exit, with no knowledge of
# any subject under test.
bml_add_player_test(PlayerFlowDriver
        PlayerFlowDriver.cpp
        PlayerFrameCapture.cpp
        PlayerFrameCapture.h
        PlayerNavigator.cpp
        PlayerNavigator.h
        PlayerProbeApi.h
)

# An ordinary packaged Mod reads its own resource through the public SDK.
bml_add_player_test(NativeZipResourcesTest
        NativeZipResourcesTest.cpp
        ${BML_PLAYER_PROBE_SOURCES}
)
bml_add_player_test(ScriptZipSearchPathsTest
        ScriptZipSearchPathsTest.cpp
        ${BML_PLAYER_PROBE_SOURCES}
)
bml_add_player_test(ScriptWatchTest
        ScriptWatchTest.cpp
        ${BML_PLAYER_PROBE_SOURCES}
)

# The ExecuteBB physics operations, on a body the probe owns itself.
bml_add_player_test(ExecuteBBTest
        ExecuteBBTest.cpp
        ${BML_PLAYER_PROBE_SOURCES}
)

# A real native provider/consumer pair for the public interface registry. The
# consumer is the probe; the provider also records cleanup from its destructor
# after the loader has removed its outstanding interface registrations.
bml_add_player_test(InterfaceProviderTest
        InterfaceProviderTest.cpp
        InterfaceProviderTestApi.h
)
bml_add_player_test(InterfaceConsumerTest
        InterfaceConsumerTest.cpp
        InterfaceProviderTestApi.h
        ${BML_PLAYER_PROBE_SOURCES}
)

# Exercises the supported native teardown path when a Mod omits BMLExit.
bml_add_player_test(NoExitModTest
        NoExitModTest.cpp
)
# bml_add_mod normally requires both exports; this fixture deliberately omits
# BMLExit to verify the loader's safe fallback.
set_target_properties(NoExitModTest PROPERTIES LINK_OPTIONS "/EXPORT:BMLEntry")

# A rejected native entry must not leave a command pointing into its unloaded DLL.
bml_add_player_test(RejectedEntryTest
        RejectedEntryTest.cpp
)
bml_add_player_test(RejectedEntryInspectorTest
        RejectedEntryInspectorTest.cpp
)

bml_add_player_test(BallControlTest
        BallControlTest.cpp
        GameplayInputDriver.cpp
        ${BML_PLAYER_PROBE_SOURCES}
)

# A real Native Mod consumer for the public C++ authoring facades. The ordinary
# Player runner covers registration, dispatch, shared data, and cleanup; the UI
# mod-menu scenario additionally enters and draws the contributed page.
bml_add_player_test(PublicAuthoringTest
        PublicAuthoringTest.cpp
        ${BML_PLAYER_PROBE_SOURCES}
)

# A single .imc interface drives both the native and ASMod facades. The probe
# exercises RPC and topic traffic in both directions inside the shipped Player.
bml_add_player_test(ScriptImcInteropTest
        ScriptImcInteropTest.cpp
        ${BML_PLAYER_PROBE_SOURCES}
)
bml_target_imc_api(ScriptImcInteropTest
        INPUT test.scriptinterop.imc
        SCRIPT_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/script-imc"
)

# The authored Level_01 route. The route is under review, so this probe reports
# SKIPPED until it is turned back on.
bml_add_player_test(GameplayRouteTest
        GameplayRouteTest.cpp
        GameplayInputDriver.cpp
        GameplayInputDriver.h
        GameplayPilot.cpp
        GameplayPilot.h
        PlayerBallLocator.cpp
        PlayerBallLocator.h
        ${BML_PLAYER_PROBE_SOURCES}
)

# Offers a real script graph for a script Mod to hook and retire.
bml_add_player_test(BehaviorScriptHookTest
        BehaviorScriptHookTest.cpp
        ${BML_PLAYER_PROBE_SOURCES}
)

# This fixture exercises CK2 semantics through private sources recompiled into
# the Mod. It is deliberately separate from production-composition probes.
bml_add_player_test(BehaviorRuntimeSemanticsTest
        BehaviorRuntimeSemanticsTest.cpp
        BehaviorRuntimeSemantics.cpp
        BehaviorRuntimeSemantics.h
        BehaviorLifecycleFixtureApi.h
        ${BML_PLAYER_PROBE_SOURCES}
        ${PROJECT_SOURCE_DIR}/src/Behavior/Block.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Callback.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/CKEdit.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/CKGraph.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Edit/Journal.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Edit/Program.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Edit/Ops.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Edit/Ops/Interface.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Edit/Ops/Link.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Edit/Ops/Overlay.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Edit/Ops/Structure.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Edit/Ops/Value.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Edit/Revert.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Edit/Transaction.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Execution.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/FrameStore.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Lifecycle.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Core/Layout.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Core/Parameter.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/PrototypeCatalog.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Pattern.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Relations.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Runtime.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Sessions.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Topology.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Core/Status.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Core/Value.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Watch.cpp

        ${PROJECT_SOURCE_DIR}/src/Behavior/Blocks/Hook.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Blocks/HookBlock.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Blocks/PhysicsForce.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Blocks/Text2DView.cpp

        ${PROJECT_SOURCE_DIR}/src/Behavior/Engine/Access.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Engine/Graph.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Engine/Message.cpp
        ${PROJECT_SOURCE_DIR}/src/Behavior/Engine/Pout.cpp
)
target_include_directories(BehaviorRuntimeSemanticsTest PRIVATE
        ${PROJECT_SOURCE_DIR}/src
)

bml_add_player_test(BehaviorTransportTest
        BehaviorTransportTest.cpp
        BehaviorCProbe.c
        BehaviorCProbe.h
        BehaviorTransportFixtureApi.h
        ${BML_PLAYER_PROBE_SOURCES}
)

bml_add_player_test(BehaviorDeletionTest
        BehaviorDeletionTest.cpp
        ${BML_PLAYER_PROBE_SOURCES}
)

if (BML_ENABLE_BEHAVIOR_TEST_INTERFACE)
    bml_add_player_test(BehaviorPatchTest
            BehaviorPatchTest.cpp
            BehaviorLifecycleFixtureApi.h
            ${BML_PLAYER_PROBE_SOURCES}
    )
    # This Mod links the normal import library and reaches Patches owned by BMLPlus.dll.
    target_include_directories(BehaviorPatchTest PRIVATE ${PROJECT_SOURCE_DIR}/src)
endif ()

# The published Script, Plan, and Hook facade, authored the way a Mod would
# author it. The Script is created, edited, activated, and retired entirely
# through the public Behavior interface.
bml_add_player_test(BehaviorFacadeTest
        BehaviorFacadeTest.cpp
        BehaviorLifecycleFixtureApi.h
        ${BML_PLAYER_PROBE_SOURCES}
)

# Registers the BallSticky assets through the public Mod API, lets the shipped
# level flow select that ball, and verifies the NewBallType Behavior Patch in
# the live Gameplay graph.
bml_add_player_test(NewBallTypeTest
        NewBallTypeTest.cpp
        PlayerBallLocator.cpp
        PlayerBallLocator.h
        ${BML_PLAYER_PROBE_SOURCES}
)
