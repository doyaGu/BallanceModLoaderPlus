add_bml_test(BehaviorAuthoringTest
        SOURCES BehaviorAuthoringTest.cpp
        DEPENDENCIES VirtoolsSDK::CK2 VirtoolsSDK::VxMath
)

add_bml_test(BehaviorExecutionTest
        SOURCES
        BehaviorExecutionTest.cpp
        ${BML_SOURCE_DIR}/Behavior/Execution.cpp
        ${BML_SOURCE_DIR}/Behavior/FrameStore.cpp
)

add_bml_test(BehaviorExecutionAllocationTest
        SOURCES
        BehaviorExecutionAllocationTest.cpp
        ${BML_SOURCE_DIR}/Behavior/Execution.cpp
        ${BML_SOURCE_DIR}/Behavior/FrameStore.cpp
)

add_bml_test(BehaviorSessionTest
        SOURCES
        BehaviorSessionTest.cpp
        BehaviorSessionTestStubs.cpp
        ${BML_SOURCE_DIR}/Behavior/Sessions.cpp
        ${BML_SOURCE_DIR}/Behavior/Execution.cpp
        ${BML_SOURCE_DIR}/Behavior/FrameStore.cpp
        ${BML_SOURCE_DIR}/Behavior/Watch.cpp
        ${BML_SOURCE_DIR}/Behavior/Callback.cpp
)
target_include_directories(BehaviorSessionTest PRIVATE
        "${VIRTOOLS_SDK_INCLUDE_DIR}"
)

add_bml_test(BehaviorPrototypeCatalogTest
        SOURCES
        BehaviorPrototypeCatalogTest.cpp
        ${BML_SOURCE_DIR}/Behavior/PrototypeCatalog.cpp
)
target_include_directories(BehaviorPrototypeCatalogTest PRIVATE
        "${VIRTOOLS_SDK_INCLUDE_DIR}"
)

add_bml_test(BehaviorLifecycleTest
        SOURCES
        BehaviorLifecycleTest.cpp
        ${BML_SOURCE_DIR}/Behavior/Lifecycle.cpp
)

set(BML_BEHAVIOR_PROGRAM_TEST_SOURCES
        BehaviorBlockTestStubs.cpp
        ${BML_SOURCE_DIR}/Behavior/Block.cpp
        ${BML_SOURCE_DIR}/Behavior/Callback.cpp
        ${BML_SOURCE_DIR}/Behavior/Edit/Program.cpp
        ${BML_SOURCE_DIR}/Behavior/Pattern.cpp
        ${BML_SOURCE_DIR}/Behavior/Edit/Ops.cpp
        ${BML_SOURCE_DIR}/Behavior/Execution.cpp
        ${BML_SOURCE_DIR}/Behavior/FrameStore.cpp
        ${BML_SOURCE_DIR}/Behavior/Topology.cpp
        ${BML_SOURCE_DIR}/Behavior/Core/Value.cpp
)

add_bml_test(BehaviorScriptTest
        SOURCES
        BehaviorScriptTest.cpp
        ${BML_SOURCE_DIR}/Behavior/Script.cpp
        ${BML_BEHAVIOR_PROGRAM_TEST_SOURCES}
        DEPENDENCIES VirtoolsSDK::CK2 VirtoolsSDK::VxMath
)
target_compile_definitions(BehaviorScriptTest PRIVATE
        BML_BEHAVIOR_SCRIPT_DOMAIN_ONLY=1)
target_include_directories(BehaviorScriptTest PRIVATE
        "${VIRTOOLS_SDK_INCLUDE_DIR}"
)

add_bml_test(BehaviorCallbackTest
        SOURCES
        BehaviorCallbackTest.cpp
        ${BML_SOURCE_DIR}/Behavior/Callback.cpp
        ${BML_SOURCE_DIR}/Behavior/Blocks/Hook.cpp
)
target_include_directories(BehaviorCallbackTest PRIVATE
        "${VIRTOOLS_SDK_INCLUDE_DIR}"
)

add_bml_test(BehaviorWatchTest
        SOURCES
        BehaviorWatchTest.cpp
        ${BML_SOURCE_DIR}/Behavior/Watch.cpp
        ${BML_SOURCE_DIR}/Behavior/Callback.cpp
)
target_include_directories(BehaviorWatchTest PRIVATE
        "${VIRTOOLS_SDK_INCLUDE_DIR}"
)

add_bml_test(BehaviorTopologyTest
        SOURCES
        BehaviorTopologyTest.cpp
        ${BML_SOURCE_DIR}/Behavior/Topology.cpp
        DEPENDENCIES VirtoolsSDK::CK2 VirtoolsSDK::VxMath
)

add_bml_test(BehaviorRelationsTest
        SOURCES
        BehaviorRelationsTest.cpp
        ${BML_SOURCE_DIR}/Behavior/Relations.cpp
        DEPENDENCIES VirtoolsSDK::CK2 VirtoolsSDK::VxMath
)

add_bml_test(BehaviorSelectionTest
        SOURCES
        BehaviorSelectionTest.cpp
        ${BML_SOURCE_DIR}/Behavior/Install/Selection.cpp
        DEPENDENCIES VirtoolsSDK::CK2 VirtoolsSDK::VxMath
)

add_bml_test(BehaviorSelectionAllocationTest
        SOURCES
        BehaviorSelectionAllocationTest.cpp
        ${BML_SOURCE_DIR}/Behavior/Install/Selection.cpp
        DEPENDENCIES VirtoolsSDK::CK2 VirtoolsSDK::VxMath
)

add_bml_test(BehaviorOpsTest
        SOURCES
        BehaviorOpsTest.cpp
        BehaviorBlockTestStubs.cpp
        ${BML_SOURCE_DIR}/Behavior/Edit/Ops.cpp
        ${BML_SOURCE_DIR}/Behavior/Execution.cpp
        ${BML_SOURCE_DIR}/Behavior/FrameStore.cpp
        ${BML_SOURCE_DIR}/Behavior/Core/Value.cpp
        DEPENDENCIES VirtoolsSDK::CK2 VirtoolsSDK::VxMath
)

add_bml_test(BehaviorProgramTest
        SOURCES
        BehaviorProgramTest.cpp
        ${BML_BEHAVIOR_PROGRAM_TEST_SOURCES}
        DEPENDENCIES VirtoolsSDK::CK2 VirtoolsSDK::VxMath
)

add_bml_test(BehaviorValueTest
        SOURCES
        BehaviorValueTest.cpp
        ${BML_SOURCE_DIR}/Behavior/Core/Value.cpp
)
target_include_directories(BehaviorValueTest PRIVATE
        "${VIRTOOLS_SDK_INCLUDE_DIR}"
)

add_bml_test(BehaviorTextTest
        SOURCES
        BehaviorTextTest.cpp
        ${BML_SOURCE_DIR}/Api/Behavior/Text.cpp
)

# The transaction fixture supplies Engine::Send and needs a real CK context.
get_filename_component(behavior_sdk_root "${VIRTOOLS_SDK_INCLUDE_DIR}" DIRECTORY)
if(EXISTS "${behavior_sdk_root}/Bin/CK2.dll")
    get_target_property(behavior_sources BML SOURCES)
    list(FILTER behavior_sources INCLUDE REGEX "^Behavior/.*[.]cpp$")
    list(FILTER behavior_sources EXCLUDE REGEX "/(CKPrototypeSource|Message|Sessions|Script|ScriptHelper|Text2DView|PhysicsForce)[.]cpp$")
    list(TRANSFORM behavior_sources PREPEND "${BML_SOURCE_DIR}/")
    add_bml_test(BehaviorTransactionFailureTest
            SOURCES BehaviorTransactionFailureTest.cpp ${behavior_sources}
            DEPENDENCIES VirtoolsSDK::CK2 VirtoolsSDK::VxMath
    )
    set_tests_properties(BehaviorTransactionFailureTest PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${behavior_sdk_root}/Bin")
    add_bml_test(BehaviorLiveAccessTest
            SOURCES BehaviorLiveAccessTest.cpp ${behavior_sources}
            ${BML_SOURCE_DIR}/Behavior/Engine/Message.cpp
            ${BML_SOURCE_DIR}/Behavior/Sessions.cpp
            DEPENDENCIES VirtoolsSDK::CK2 VirtoolsSDK::VxMath
    )
    set_tests_properties(BehaviorLiveAccessTest PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${behavior_sdk_root}/Bin")
endif()
