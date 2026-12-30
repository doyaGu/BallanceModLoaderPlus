add_bml_test(BehaviorAuthoringTest SOURCES BehaviorAuthoringTest.cpp)

get_filename_component(behavior_sdk_root "${VIRTOOLS_SDK_INCLUDE_DIR}" DIRECTORY)
if(EXISTS "${behavior_sdk_root}/Bin/CK2.dll")
    add_library(BehaviorPrototypes SHARED PrototypeFixture.cpp)
    target_link_libraries(BehaviorPrototypes PRIVATE VirtoolsSDK::CK2 VirtoolsSDK::VxMath)
    target_compile_options(BehaviorPrototypes PRIVATE /Zc:strictStrings-)
    add_bml_test(BehaviorRuntimeTest
            SOURCES BehaviorRuntimeTest.cpp Consumer.c NativeConsumer.cpp
            ${BML_SOURCE_DIR}/Behavior/Calls.cpp
            ${BML_SOURCE_DIR}/Behavior/World.cpp
            ${BML_SOURCE_DIR}/Behavior/NamedBlocks.cpp
            ${BML_SOURCE_DIR}/Api/ObjectRefs.cpp
            ${BML_SOURCE_DIR}/Utils/StringUtils.cpp
            DEPENDENCIES VirtoolsSDK::CK2 VirtoolsSDK::VxMath BehaviorPrototypes)
    target_include_directories(BehaviorRuntimeTest BEFORE PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/deps/utf8.h")
    target_compile_definitions(BehaviorRuntimeTest PRIVATE
            VX_MALLOC BML_TEST_PROTOTYPE_FIXTURE="$<TARGET_FILE:BehaviorPrototypes>")
    set_tests_properties(BehaviorRuntimeTest PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${behavior_sdk_root}/Bin")
endif()
