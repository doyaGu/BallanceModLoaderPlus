add_bml_test(ResultTest
        SOURCES ResultTest.cpp
)

add_bml_test(ConfigTest
            SOURCES
            ConfigTest.cpp
            ${BML_SOURCE_DIR}/Config/Config.cpp
            ${BML_SOURCE_DIR}/Config/Config.h
            ${BML_SOURCE_DIR}/Config/ConfigStore.cpp
            ${BML_SOURCE_DIR}/Config/ConfigStore.h
            ${BML_SOURCE_DIR}/Config/BMLConfigMigration.cpp
            ${BML_SOURCE_DIR}/Config/BMLConfigMigration.h
            DEPENDENCIES
            BMLUtils
            CK2
            VxMath
    )
    target_compile_definitions(ConfigTest PRIVATE
            BML_TEST_FONT_DIRECTORY="${PROJECT_SOURCE_DIR}/packaging/runtime/ModLoader/Fonts"
    )

add_bml_test(NativeModRegistryTest
        SOURCES
        NativeModRegistryTest.cpp
        ${BML_SOURCE_DIR}/Loader/NativeModRegistry.cpp
        ${BML_SOURCE_DIR}/Loader/NativeModRegistry.h
)

add_bml_test(ObjectRefsTest
        SOURCES
        ObjectRefsTest.cpp
        ${BML_SOURCE_DIR}/Api/ObjectRefs.cpp
        DEPENDENCIES CK2 VxMath
)

add_bml_test(DataShareTest
        SOURCES
        DataShareTest.cpp
        ${BML_SOURCE_DIR}/DataShare/DataShare.cpp
        ${BML_SOURCE_DIR}/Loader/ModCallFrame.cpp
        ${BML_SOURCE_DIR}/Loader/ModResourceRegistry.cpp
)

add_bml_test(ModResourceRegistryTest
        SOURCES
        ModResourceRegistryTest.cpp
        ${BML_SOURCE_DIR}/Loader/ModCallFrame.cpp
        ${BML_SOURCE_DIR}/Loader/ModResourceRegistry.cpp
)

add_bml_test(ModProtocolTest
        SOURCES ModProtocolTest.cpp
)

add_bml_test(ModDefinitionTest
        SOURCES ModDefinitionTest.cpp
)

add_bml_test(ModRuntimeTest
        SOURCES
        ModRuntimeTest.cpp
        ModRuntimeTestPeerTu.cpp
        ModRuntimeTestPeerTu.h
)

add_bml_test(ModRuntimeNoFormatTest
        SOURCES
        ModRuntimeTest.cpp
        ModRuntimeTestPeerTu.cpp
        ModRuntimeTestPeerTu.h
)
target_compile_definitions(ModRuntimeNoFormatTest PRIVATE BML_NO_STD_FORMAT=1)

add_bml_test(Phase2ServicesTest
        SOURCES
        Phase2ServicesTest.cpp
)
target_compile_definitions(Phase2ServicesTest PRIVATE BML_EXPORTS)

add_bml_test(InputApiSteadyStateTest
        SOURCES
        InputApiSteadyStateTest.cpp
        ${BML_SOURCE_DIR}/Api/InputApi.cpp
        ${BML_SOURCE_DIR}/Loader/ModCallFrame.cpp
        ${BML_SOURCE_DIR}/Loader/ModResourceRegistry.cpp
        DEPENDENCIES CK2 VxMath
)
target_compile_definitions(InputApiSteadyStateTest PRIVATE BML_EXPORTS)

add_bml_test(DebugUtilitiesBehaviorTest
        SOURCES
        DebugUtilitiesBehaviorTest.cpp
        ${PROJECT_SOURCE_DIR}/mods/DebugUtilities/DebugUtilities.cpp
        ${PROJECT_SOURCE_DIR}/mods/DebugUtilities/DebugCommands.cpp
        DEPENDENCIES BML::Behavior CK2 VxMath
)
target_include_directories(DebugUtilitiesBehaviorTest PRIVATE
        "${PROJECT_SOURCE_DIR}/mods/DebugUtilities")
target_compile_definitions(DebugUtilitiesBehaviorTest PRIVATE BML_EXPORTS)

add_bml_test(DualBallControlBehaviorTest
        SOURCES
        DualBallControlBehaviorTest.cpp
        ${PROJECT_SOURCE_DIR}/mods/DualBallControl/DualBallControl.cpp
        DEPENDENCIES BML::Behavior CK2 VxMath
)
target_include_directories(DualBallControlBehaviorTest PRIVATE
        "${PROJECT_SOURCE_DIR}/mods/DualBallControl")
target_compile_definitions(DualBallControlBehaviorTest PRIVATE BML_EXPORTS)

add_bml_test(SegmentCommandBehaviorTest
        SOURCES
        SegmentCommandBehaviorTest.cpp
        ${PROJECT_SOURCE_DIR}/mods/Segment/CommandSeg.cpp
        ${PROJECT_SOURCE_DIR}/mods/Segment/Segment.cpp
        ${PROJECT_SOURCE_DIR}/mods/Segment/PerLevelSegmentState.cpp
        DEPENDENCIES CK2 VxMath
)
target_include_directories(SegmentCommandBehaviorTest PRIVATE
        "${PROJECT_SOURCE_DIR}/mods/Segment"
        "${PROJECT_SOURCE_DIR}/deps/imgui")
target_compile_definitions(SegmentCommandBehaviorTest PRIVATE BML_EXPORTS)

add_bml_test(NativeModTest
    SOURCES NativeModTest.cpp
        ${BML_SOURCE_DIR}/Loader/NativeMod.cpp
        ${BML_SOURCE_DIR}/Loader/ModDefinitionValidation.cpp
    DEPENDENCIES CK2 VxMath)

add_bml_test(ModRecordTest
    SOURCES ModRecordTest.cpp
    DEPENDENCIES CK2 VxMath)

add_bml_test(ModDefinitionValidationTest
    SOURCES ModDefinitionValidationTest.cpp ${BML_SOURCE_DIR}/Loader/ModDefinitionValidation.cpp)

add_library(GateC1StaticHelper STATIC
    GateC1StaticHelper.cpp
    GateC1StaticHelper.h
)
target_include_directories(GateC1StaticHelper PUBLIC
    "${BML_INCLUDE_DIR}"
    "${BML_ABI_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_definitions(GateC1StaticHelper PRIVATE
    BML_EXPORTS
)
add_dependencies(GateC1StaticHelper BML_BuildVersionHeader)

add_library(GateC1ForeignHelper SHARED
    GateC1ForeignHelper.cpp
    GateC1ForeignHelper.h
)
target_include_directories(GateC1ForeignHelper PUBLIC
    "${BML_INCLUDE_DIR}"
    "${BML_ABI_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_compile_definitions(GateC1ForeignHelper PRIVATE
    GATE_C1_FOREIGN_EXPORTS
)
set_target_properties(GateC1ForeignHelper PROPERTIES
    FOLDER "Tests"
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN TRUE
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
add_dependencies(GateC1ForeignHelper BML_BuildVersionHeader)

add_executable(GateC1HostContractTest
    GateC1HostContractTest.cpp
    $<TARGET_OBJECTS:BML_Objects>
)
target_include_directories(GateC1HostContractTest PRIVATE
    "${BML_INCLUDE_DIR}"
    "${BML_ABI_INCLUDE_DIR}"
    "${BML_SOURCE_DIR}"
    "${BML_SOURCE_DIR}/Utils"
    "${IMGUI_SOURCE_DIR}"
    "${BML_BUILD_VERSION_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
if (BML_WITH_ANGELSCRIPT)
    target_include_directories(GateC1HostContractTest PRIVATE
        "${BML_SOURCE_DIR}/AngelScript"
        "${CKANGELSCRIPT_INCLUDE_DIR}"
        "${CKANGELSCRIPT_ANGELSCRIPT_INCLUDE_DIR}"
    )
endif ()
target_link_libraries(GateC1HostContractTest PRIVATE
    gtest_main
    gmock
    GateC1StaticHelper
    GateC1ForeignHelper
    BML::CK2
    BML::VxMath
    BMLUtils
    onig
)
if (BML_RUNTIME_SDL)
    target_link_libraries(GateC1HostContractTest PRIVATE SDL3::SDL3)
else ()
    target_link_libraries(GateC1HostContractTest PRIVATE minhook)
endif ()
if (WIN32)
    target_link_libraries(GateC1HostContractTest PRIVATE imm32 comctl32 ole32 oleaut32 uuid)
endif ()
target_compile_definitions(GateC1HostContractTest PRIVATE
    BML_RUNTIME_SDL=${BML_RUNTIME_SDL}
    IMGUI_USER_CONFIG="BMLImGuiConfig.h"
    BML_BUILD_CONFIGURATION="$<CONFIG>"
    BML_EXPORTS
    IMGUI_EXPORT
    BML_TEST
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    BML_ENABLE_ANGELSCRIPT=$<BOOL:${BML_WITH_ANGELSCRIPT}>
    BML_ENABLE_BEHAVIOR_TEST_INTERFACE=$<BOOL:${BML_ENABLE_BEHAVIOR_TEST_INTERFACE}>
    BML_ENABLE_UI_AUTOMATION=$<BOOL:${BML_BUILD_UI_AUTOMATION}>
)
target_compile_options(GateC1HostContractTest PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/Zc:strictStrings->
)
set_target_properties(GateC1HostContractTest PROPERTIES
    FOLDER "Tests"
    BUILD_RPATH "$<TARGET_FILE_DIR:GateC1ForeignHelper>"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
add_dependencies(GateC1HostContractTest BML_BuildVersionHeader)
add_test(NAME GateC1HostContractTest COMMAND $<TARGET_FILE:GateC1HostContractTest>)

add_executable(EventApiContractTest
    EventApiContractTest.cpp
    $<TARGET_OBJECTS:BML_Objects>
)
target_include_directories(EventApiContractTest PRIVATE
    "${BML_INCLUDE_DIR}"
    "${BML_ABI_INCLUDE_DIR}"
    "${BML_SOURCE_DIR}"
    "${BML_SOURCE_DIR}/Utils"
    "${IMGUI_SOURCE_DIR}"
    "${BML_BUILD_VERSION_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
if (BML_WITH_ANGELSCRIPT)
    target_include_directories(EventApiContractTest PRIVATE
        "${BML_SOURCE_DIR}/AngelScript"
        "${CKANGELSCRIPT_INCLUDE_DIR}"
        "${CKANGELSCRIPT_ANGELSCRIPT_INCLUDE_DIR}"
    )
    if (TARGET CKAngelScript)
        add_dependencies(EventApiContractTest CKAngelScript)
        target_compile_definitions(EventApiContractTest PRIVATE
            "BML_TEST_ANGELSCRIPT_PLUGIN_PATH=\"$<TARGET_FILE:CKAngelScript>\""
        )
    elseif (DEFINED CKANGELSCRIPT_RUNTIME_DLL AND NOT "${CKANGELSCRIPT_RUNTIME_DLL}" STREQUAL "")
        target_compile_definitions(EventApiContractTest PRIVATE
            "BML_TEST_ANGELSCRIPT_PLUGIN_PATH=\"${CKANGELSCRIPT_RUNTIME_DLL}\""
        )
    endif ()
endif ()
target_link_libraries(EventApiContractTest PRIVATE
    gtest_main
    gmock
    GateC1ForeignHelper
    BML::CK2
    BML::VxMath
    BMLUtils
    onig
)
if (BML_RUNTIME_SDL)
    target_link_libraries(EventApiContractTest PRIVATE SDL3::SDL3)
else ()
    target_link_libraries(EventApiContractTest PRIVATE minhook)
endif ()
if (WIN32)
    target_link_libraries(EventApiContractTest PRIVATE imm32 comctl32 ole32 oleaut32 uuid)
endif ()
target_compile_definitions(EventApiContractTest PRIVATE
    BML_RUNTIME_SDL=${BML_RUNTIME_SDL}
    IMGUI_USER_CONFIG="BMLImGuiConfig.h"
    BML_BUILD_CONFIGURATION="$<CONFIG>"
    BML_EXPORTS
    IMGUI_EXPORT
    BML_TEST
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    BML_ENABLE_ANGELSCRIPT=$<BOOL:${BML_WITH_ANGELSCRIPT}>
    BML_ENABLE_BEHAVIOR_TEST_INTERFACE=$<BOOL:${BML_ENABLE_BEHAVIOR_TEST_INTERFACE}>
    BML_ENABLE_UI_AUTOMATION=$<BOOL:${BML_BUILD_UI_AUTOMATION}>
)
target_compile_options(EventApiContractTest PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/Zc:strictStrings->
)
set_target_properties(EventApiContractTest PROPERTIES
    FOLDER "Tests"
    BUILD_RPATH "$<TARGET_FILE_DIR:GateC1ForeignHelper>"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
add_dependencies(EventApiContractTest BML_BuildVersionHeader)
add_test(NAME EventApiContractTest COMMAND $<TARGET_FILE:EventApiContractTest>)

add_executable(HostLifecycleTest
    HostLifecycleTest.cpp
    $<TARGET_OBJECTS:BML_Objects>
)
target_include_directories(HostLifecycleTest PRIVATE
    "${BML_INCLUDE_DIR}"
    "${BML_ABI_INCLUDE_DIR}"
    "${BML_SOURCE_DIR}"
    "${BML_SOURCE_DIR}/Utils"
    "${IMGUI_SOURCE_DIR}"
    "${BML_BUILD_VERSION_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
if (BML_WITH_ANGELSCRIPT)
    target_include_directories(HostLifecycleTest PRIVATE
        "${BML_SOURCE_DIR}/AngelScript"
        "${CKANGELSCRIPT_INCLUDE_DIR}"
        "${CKANGELSCRIPT_ANGELSCRIPT_INCLUDE_DIR}"
    )
    if (TARGET CKAngelScript)
        add_dependencies(HostLifecycleTest CKAngelScript)
        target_compile_definitions(HostLifecycleTest PRIVATE
            "BML_TEST_ANGELSCRIPT_PLUGIN_PATH=\"$<TARGET_FILE:CKAngelScript>\""
        )
    elseif (DEFINED CKANGELSCRIPT_RUNTIME_DLL AND NOT "${CKANGELSCRIPT_RUNTIME_DLL}" STREQUAL "")
        target_compile_definitions(HostLifecycleTest PRIVATE
            "BML_TEST_ANGELSCRIPT_PLUGIN_PATH=\"${CKANGELSCRIPT_RUNTIME_DLL}\""
        )
    endif ()
endif ()
target_link_libraries(HostLifecycleTest PRIVATE
    gtest_main
    gmock
    BML::CK2
    BML::VxMath
    BMLUtils
    onig
)
if (BML_RUNTIME_SDL)
    target_link_libraries(HostLifecycleTest PRIVATE SDL3::SDL3)
else ()
    target_link_libraries(HostLifecycleTest PRIVATE minhook)
endif ()
if (WIN32)
    target_link_libraries(HostLifecycleTest PRIVATE imm32 comctl32 ole32 oleaut32 uuid)
endif ()
target_compile_definitions(HostLifecycleTest PRIVATE
    BML_RUNTIME_SDL=${BML_RUNTIME_SDL}
    IMGUI_USER_CONFIG="BMLImGuiConfig.h"
    BML_BUILD_CONFIGURATION="$<CONFIG>"
    BML_EXPORTS
    IMGUI_EXPORT
    BML_TEST
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    BML_ENABLE_ANGELSCRIPT=$<BOOL:${BML_WITH_ANGELSCRIPT}>
    BML_ENABLE_BEHAVIOR_TEST_INTERFACE=$<BOOL:${BML_ENABLE_BEHAVIOR_TEST_INTERFACE}>
    BML_ENABLE_UI_AUTOMATION=$<BOOL:${BML_BUILD_UI_AUTOMATION}>
)
target_compile_options(HostLifecycleTest PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/Zc:strictStrings->
)
set_target_properties(HostLifecycleTest PROPERTIES
    FOLDER "Tests"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
add_dependencies(HostLifecycleTest BML_BuildVersionHeader)
add_test(NAME HostLifecycleTest COMMAND $<TARGET_FILE:HostLifecycleTest>)

add_executable(UiFrameProtocolTest
    UiFrameProtocolTest.cpp
    $<TARGET_OBJECTS:BML_Objects>
)
target_include_directories(UiFrameProtocolTest PRIVATE
    "${BML_INCLUDE_DIR}"
    "${BML_ABI_INCLUDE_DIR}"
    "${BML_SOURCE_DIR}"
    "${BML_SOURCE_DIR}/Utils"
    "${IMGUI_SOURCE_DIR}"
    "${BML_BUILD_VERSION_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
if (BML_WITH_ANGELSCRIPT)
    target_include_directories(UiFrameProtocolTest PRIVATE
        "${BML_SOURCE_DIR}/AngelScript"
        "${CKANGELSCRIPT_INCLUDE_DIR}"
        "${CKANGELSCRIPT_ANGELSCRIPT_INCLUDE_DIR}"
    )
    if (TARGET CKAngelScript)
        add_dependencies(UiFrameProtocolTest CKAngelScript)
        target_compile_definitions(UiFrameProtocolTest PRIVATE
            "BML_TEST_ANGELSCRIPT_PLUGIN_PATH=\"$<TARGET_FILE:CKAngelScript>\""
        )
    elseif (DEFINED CKANGELSCRIPT_RUNTIME_DLL AND NOT "${CKANGELSCRIPT_RUNTIME_DLL}" STREQUAL "")
        target_compile_definitions(UiFrameProtocolTest PRIVATE
            "BML_TEST_ANGELSCRIPT_PLUGIN_PATH=\"${CKANGELSCRIPT_RUNTIME_DLL}\""
        )
    endif ()
endif ()
target_link_libraries(UiFrameProtocolTest PRIVATE
    GateC1ForeignHelper
    gtest_main
    gmock
    BML::CK2
    BML::VxMath
    BMLUtils
    onig
)
if (BML_RUNTIME_SDL)
    target_link_libraries(UiFrameProtocolTest PRIVATE SDL3::SDL3)
else ()
    target_link_libraries(UiFrameProtocolTest PRIVATE minhook)
endif ()
if (WIN32)
    target_link_libraries(UiFrameProtocolTest PRIVATE imm32 comctl32 ole32 oleaut32 uuid)
endif ()
target_compile_definitions(UiFrameProtocolTest PRIVATE
    BML_RUNTIME_SDL=${BML_RUNTIME_SDL}
    IMGUI_USER_CONFIG="BMLImGuiConfig.h"
    BML_BUILD_CONFIGURATION="$<CONFIG>"
    BML_EXPORTS
    IMGUI_EXPORT
    BML_TEST
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    BML_ENABLE_ANGELSCRIPT=$<BOOL:${BML_WITH_ANGELSCRIPT}>
    BML_ENABLE_BEHAVIOR_TEST_INTERFACE=$<BOOL:${BML_ENABLE_BEHAVIOR_TEST_INTERFACE}>
    BML_ENABLE_UI_AUTOMATION=$<BOOL:${BML_BUILD_UI_AUTOMATION}>
)
target_compile_options(UiFrameProtocolTest PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/Zc:strictStrings->
)
set_target_properties(UiFrameProtocolTest PROPERTIES
    FOLDER "Tests"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
add_dependencies(UiFrameProtocolTest BML_BuildVersionHeader)
add_test(NAME UiFrameProtocolTest COMMAND $<TARGET_FILE:UiFrameProtocolTest>)

set(BML_BUILTIN_MODS_TEST_SOURCES
    BuiltinModsBehaviorTest.cpp
    "${PROJECT_SOURCE_DIR}/mods/DynamicFov/DynamicFov.cpp"
    "${PROJECT_SOURCE_DIR}/mods/DualBallControl/DualBallControl.cpp"
    "${PROJECT_SOURCE_DIR}/mods/NewSpawn/NewSpawn.cpp"
    "${PROJECT_SOURCE_DIR}/mods/BallSticky/BallSticky.cpp"
    "${PROJECT_SOURCE_DIR}/mods/DebugUtilities/DebugUtilities.cpp"
    "${PROJECT_SOURCE_DIR}/mods/DebugUtilities/DebugCommands.cpp"
)
set_source_files_properties("${PROJECT_SOURCE_DIR}/mods/DynamicFov/DynamicFov.cpp"
    PROPERTIES COMPILE_DEFINITIONS "BML_GetModInterface=BML_GetModInterface_DynamicFov")
set_source_files_properties("${PROJECT_SOURCE_DIR}/mods/DualBallControl/DualBallControl.cpp"
    PROPERTIES COMPILE_DEFINITIONS "BML_GetModInterface=BML_GetModInterface_DualBallControl")
set_source_files_properties("${PROJECT_SOURCE_DIR}/mods/NewSpawn/NewSpawn.cpp"
    PROPERTIES COMPILE_DEFINITIONS "BML_GetModInterface=BML_GetModInterface_NewSpawn")
set_source_files_properties("${PROJECT_SOURCE_DIR}/mods/BallSticky/BallSticky.cpp"
    PROPERTIES COMPILE_DEFINITIONS "BML_GetModInterface=BML_GetModInterface_BallSticky")
set_source_files_properties("${PROJECT_SOURCE_DIR}/mods/DebugUtilities/DebugUtilities.cpp"
    PROPERTIES COMPILE_DEFINITIONS "BML_GetModInterface=BML_GetModInterface_DebugUtilities")

add_library(BuiltinModsPrototypeFixture SHARED BuiltinModsPrototypeFixture.cpp)
target_link_libraries(BuiltinModsPrototypeFixture PRIVATE BML::CK2 BML::VxMath)

add_executable(BuiltinModsBehaviorTest
    ${BML_BUILTIN_MODS_TEST_SOURCES}
    $<TARGET_OBJECTS:BML_Objects>
)
target_include_directories(BuiltinModsBehaviorTest PRIVATE
    "${BML_INCLUDE_DIR}"
    "${BML_ABI_INCLUDE_DIR}"
    "${BML_SOURCE_DIR}"
    "${BML_SOURCE_DIR}/Utils"
    "${IMGUI_SOURCE_DIR}"
    "${BML_BUILD_VERSION_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${PROJECT_SOURCE_DIR}/mods/DynamicFov"
    "${PROJECT_SOURCE_DIR}/mods/DualBallControl"
    "${PROJECT_SOURCE_DIR}/mods/NewSpawn"
    "${PROJECT_SOURCE_DIR}/mods/BallSticky"
    "${PROJECT_SOURCE_DIR}/mods/DebugUtilities"
)
if (BML_WITH_ANGELSCRIPT)
    target_include_directories(BuiltinModsBehaviorTest PRIVATE
        "${BML_SOURCE_DIR}/AngelScript"
        "${CKANGELSCRIPT_INCLUDE_DIR}"
        "${CKANGELSCRIPT_ANGELSCRIPT_INCLUDE_DIR}"
    )
endif ()
target_link_libraries(BuiltinModsBehaviorTest PRIVATE
    BuiltinModsPrototypeFixture
    gtest_main
    gmock
    BML::CK2
    BML::VxMath
    BMLUtils
    onig
)
if (BML_RUNTIME_SDL)
    target_link_libraries(BuiltinModsBehaviorTest PRIVATE SDL3::SDL3)
else ()
    target_link_libraries(BuiltinModsBehaviorTest PRIVATE minhook)
endif ()
if (WIN32)
    target_link_libraries(BuiltinModsBehaviorTest PRIVATE imm32 comctl32 ole32 oleaut32 uuid)
endif ()
target_compile_definitions(BuiltinModsBehaviorTest PRIVATE
    BML_TEST_PROTOTYPE_FIXTURE="$<TARGET_FILE:BuiltinModsPrototypeFixture>"
    BML_RUNTIME_SDL=${BML_RUNTIME_SDL}
    IMGUI_USER_CONFIG="BMLImGuiConfig.h"
    BML_BUILD_CONFIGURATION="$<CONFIG>"
    BML_EXPORTS
    IMGUI_EXPORT
    BML_TEST
    _WIN32_WINNT=0x0A00
    WINVER=0x0A00
    BML_ENABLE_ANGELSCRIPT=$<BOOL:${BML_WITH_ANGELSCRIPT}>
    BML_ENABLE_BEHAVIOR_TEST_INTERFACE=$<BOOL:${BML_ENABLE_BEHAVIOR_TEST_INTERFACE}>
    BML_ENABLE_UI_AUTOMATION=$<BOOL:${BML_BUILD_UI_AUTOMATION}>
)
target_compile_options(BuiltinModsBehaviorTest PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/Zc:strictStrings->
)
set_target_properties(BuiltinModsBehaviorTest PROPERTIES
    FOLDER "Tests"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
add_dependencies(BuiltinModsBehaviorTest BML_BuildVersionHeader)
add_test(NAME BuiltinModsBehaviorTest COMMAND $<TARGET_FILE:BuiltinModsBehaviorTest>)

if (NOT BML_RUNTIME_SDL)
    # The retail CK2 destructors free storage created by the SDK's inline containers.
    foreach (fixture IN ITEMS DebugUtilitiesBehaviorTest DualBallControlBehaviorTest BuiltinModsBehaviorTest)
        target_compile_definitions(${fixture} PRIVATE VX_MALLOC)
    endforeach ()
endif ()

if (BML_BUILD_UI_AUTOMATION)
    foreach (_bml_obj_test IN ITEMS
            GateC1HostContractTest
            EventApiContractTest
            HostLifecycleTest
            UiFrameProtocolTest
            BuiltinModsBehaviorTest)
        target_include_directories(${_bml_obj_test} PRIVATE
                "${PROJECT_SOURCE_DIR}/tests/ui"
                ${imgui_test_engine_SOURCE_DIR}
                ${IMGUI_TEST_ENGINE_DIR}
        )
    endforeach ()
endif ()

if (BML_RUNTIME_SDL)
    add_bml_test(VTablePatchTest
        SOURCES
            VTablePatchTest.cpp
            ${BML_SOURCE_DIR}/Hooks/VTablePatchSdl.cpp
        DEPENDENCIES
            SDL3::SDL3
    )
else ()
    add_bml_test(VTablePatchTest
        SOURCES
            VTablePatchTest.cpp
            ${BML_SOURCE_DIR}/Hooks/VTablePatchWin32.cpp
    )
endif ()
target_compile_definitions(VTablePatchTest PRIVATE BML_RUNTIME_SDL=${BML_RUNTIME_SDL})

add_bml_test(ModDataPathTest
    SOURCES
        ModDataPathTest.cpp
        ${BML_SOURCE_DIR}/Loader/ModDataPathRegistry.cpp
        ${BML_SOURCE_DIR}/Engine/Text.cpp
    DEPENDENCIES
        CK2
        VxMath
        BMLUtils
)
target_compile_definitions(ModDataPathTest PRIVATE BML_RUNTIME_SDL=${BML_RUNTIME_SDL})
