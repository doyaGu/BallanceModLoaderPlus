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
        ${BML_SOURCE_DIR}/Loader/ModInvocationGate.cpp
)

add_bml_test(ModInvocationGateTest
        SOURCES
        ModInvocationGateTest.cpp
        ${BML_SOURCE_DIR}/Loader/ModInvocationGate.cpp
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
        ${BML_SOURCE_DIR}/Loader/ModInvocationGate.cpp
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
