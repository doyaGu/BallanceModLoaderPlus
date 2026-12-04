# Build the public IMC headers as strict C. This object target verifies source
# compatibility without introducing a C++ link boundary.
add_library(ImcCAbiCompile OBJECT ImcCAbiCompile.c)
target_include_directories(ImcCAbiCompile PRIVATE "${BML_INCLUDE_DIR}")
set_target_properties(ImcCAbiCompile PROPERTIES FOLDER "Tests")

add_library(BmlCAbiCompile OBJECT BmlCAbiCompile.c)
target_include_directories(BmlCAbiCompile PRIVATE "${BML_INCLUDE_DIR}")
set_target_properties(BmlCAbiCompile PROPERTIES FOLDER "Tests")

add_library(CommandCppAbiCompile OBJECT CommandCppAbiCompile.cpp)
target_include_directories(CommandCppAbiCompile PRIVATE "${BML_INCLUDE_DIR}")
set_target_properties(CommandCppAbiCompile PROPERTIES FOLDER "Tests")

add_library(DataShareCppAbiCompile OBJECT DataShareCppAbiCompile.cpp)
target_include_directories(DataShareCppAbiCompile PRIVATE "${BML_INCLUDE_DIR}")
set_target_properties(DataShareCppAbiCompile PROPERTIES FOLDER "Tests")

add_library(BehaviorCAbiCompile OBJECT BehaviorCAbiCompile.c)
target_include_directories(BehaviorCAbiCompile PRIVATE "${BML_INCLUDE_DIR}")
set_target_properties(BehaviorCAbiCompile PROPERTIES FOLDER "Tests")

foreach(BML_C_ABI_TARGET IN ITEMS ImcCAbiCompile BmlCAbiCompile BehaviorCAbiCompile)
    target_compile_features(${BML_C_ABI_TARGET} PRIVATE c_std_11)
endforeach()

if (MSVC)
    foreach(BML_ADVERSE_ABI_TARGET IN ITEMS
            ImcCAbiCompile
            BmlCAbiCompile
            CommandCppAbiCompile
            DataShareCppAbiCompile
            BehaviorCAbiCompile)
        target_compile_options(${BML_ADVERSE_ABI_TARGET} PRIVATE /Gz /Zp1 /WX)
    endforeach()
endif ()

# This target deliberately does not use add_bml_test(): its ImGui configuration
# must arrive through BML's public usage requirements, exactly as it does for a
# Native Mod built against the build-tree package.
add_library(ImGuiAbiConsumerCompile OBJECT ImGuiAbiConsumerCompile.cpp)
target_link_libraries(ImGuiAbiConsumerCompile PRIVATE BML::ImGui BML::Engine)
set_target_properties(ImGuiAbiConsumerCompile PROPERTIES FOLDER "Tests")

add_library(ExampleNativeModNoFormatCompile OBJECT
        "${PROJECT_SOURCE_DIR}/examples/native-mod/Mod.cpp")
target_link_libraries(ExampleNativeModNoFormatCompile PRIVATE BML::BML)
target_compile_definitions(ExampleNativeModNoFormatCompile PRIVATE BML_NO_STD_FORMAT=1)
set_target_properties(ExampleNativeModNoFormatCompile PROPERTIES FOLDER "Tests")

add_library(Phase2HeaderCoexistenceCompile OBJECT
        Phase2HeaderCoexistenceCompile.cpp)
target_link_libraries(Phase2HeaderCoexistenceCompile PRIVATE
        BML::BML BML::Behavior BML::ImGui)
set_target_properties(Phase2HeaderCoexistenceCompile PROPERTIES FOLDER "Tests")

add_library(InTreeModsNoFormatCompile OBJECT
        "${PROJECT_SOURCE_DIR}/mods/BMLModuls/BMLModuls.cpp"
        "${PROJECT_SOURCE_DIR}/mods/BallSticky/BallSticky.cpp"
        "${PROJECT_SOURCE_DIR}/mods/CameraUtilities/CameraUtilities.cpp"
        "${PROJECT_SOURCE_DIR}/mods/DebugUtilities/DebugCommands.cpp"
        "${PROJECT_SOURCE_DIR}/mods/DebugUtilities/DebugUtilities.cpp"
        "${PROJECT_SOURCE_DIR}/mods/DeformedWB/DeformedWB.cpp"
        "${PROJECT_SOURCE_DIR}/mods/DualBallControl/DualBallControl.cpp"
        "${PROJECT_SOURCE_DIR}/mods/DynamicFov/DynamicFov.cpp"
        "${PROJECT_SOURCE_DIR}/mods/MapScripts/MapScripts.cpp"
        "${PROJECT_SOURCE_DIR}/mods/NewSpawn/NewSpawn.cpp"
        "${PROJECT_SOURCE_DIR}/mods/Segment/CommandSeg.cpp"
        "${PROJECT_SOURCE_DIR}/mods/Segment/PerLevelSegmentState.cpp"
        "${PROJECT_SOURCE_DIR}/mods/Segment/Segment.cpp"
        "${PROJECT_SOURCE_DIR}/mods/Segment/SegmentGui.cpp"
        "${PROJECT_SOURCE_DIR}/mods/SpiritTrail/SpiritTrail.cpp"
        "${PROJECT_SOURCE_DIR}/mods/TravelMode/TravelCommand.cpp"
        "${PROJECT_SOURCE_DIR}/mods/TravelMode/TravelMode.cpp")
target_include_directories(InTreeModsNoFormatCompile PRIVATE
        "${PROJECT_SOURCE_DIR}/mods"
        "${PROJECT_SOURCE_DIR}/mods/BMLModuls"
        "${PROJECT_SOURCE_DIR}/mods/BallSticky"
        "${PROJECT_SOURCE_DIR}/mods/CameraUtilities"
        "${PROJECT_SOURCE_DIR}/mods/DebugUtilities"
        "${PROJECT_SOURCE_DIR}/mods/DeformedWB"
        "${PROJECT_SOURCE_DIR}/mods/DualBallControl"
        "${PROJECT_SOURCE_DIR}/mods/DynamicFov"
        "${PROJECT_SOURCE_DIR}/mods/MapScripts"
        "${PROJECT_SOURCE_DIR}/mods/NewSpawn"
        "${PROJECT_SOURCE_DIR}/mods/Segment"
        "${PROJECT_SOURCE_DIR}/mods/SpiritTrail"
        "${PROJECT_SOURCE_DIR}/mods/TravelMode")
target_link_libraries(InTreeModsNoFormatCompile PRIVATE
        BML::BML BML::Behavior BML::ImGui)
target_compile_definitions(InTreeModsNoFormatCompile PRIVATE BML_NO_STD_FORMAT=1)
set_target_properties(InTreeModsNoFormatCompile PROPERTIES FOLDER "Tests")

# Every public C++ Behavior domain header must compile on its own. The umbrella
# remains the convenient include, not a hidden ordering requirement.
set(BML_BEHAVIOR_HEADER_COMPILE_SOURCES)
foreach(BML_BEHAVIOR_HEADER IN LISTS BML_BEHAVIOR_CPP_PUBLIC_RELATIVE_HEADERS)
    string(REPLACE "/" "_" BML_BEHAVIOR_HEADER_STEM
            "${BML_BEHAVIOR_HEADER}")
    set(BML_BEHAVIOR_HEADER_SOURCE
            "${CMAKE_CURRENT_BINARY_DIR}/behavior-public-headers/${BML_BEHAVIOR_HEADER_STEM}.cpp")
    file(WRITE "${BML_BEHAVIOR_HEADER_SOURCE}"
            "#include <${BML_BEHAVIOR_HEADER}>\n")
    list(APPEND BML_BEHAVIOR_HEADER_COMPILE_SOURCES
            "${BML_BEHAVIOR_HEADER_SOURCE}")
endforeach()
add_library(BehaviorHeadersCompile OBJECT
        ${BML_BEHAVIOR_HEADER_COMPILE_SOURCES})
target_include_directories(BehaviorHeadersCompile PRIVATE "${BML_INCLUDE_DIR}")
target_link_libraries(BehaviorHeadersCompile PRIVATE
        CK2 VxMath)
target_compile_definitions(BehaviorHeadersCompile PRIVATE "BML_EXPORTS")
set_target_properties(BehaviorHeadersCompile PROPERTIES FOLDER "Tests")
set_property(TARGET BehaviorHeadersCompile PROPERTY CXX_STANDARD 17)

# Every named Block adapter must compile through its own installed include.
set(BML_BEHAVIOR_BLOCK_HEADER_COMPILE_SOURCES)
foreach(BML_BEHAVIOR_BLOCK_HEADER
        IN LISTS BML_BEHAVIOR_BLOCK_PUBLIC_RELATIVE_HEADERS)
    string(REPLACE "/" "_" BML_BEHAVIOR_BLOCK_HEADER_STEM
            "${BML_BEHAVIOR_BLOCK_HEADER}")
    set(BML_BEHAVIOR_BLOCK_HEADER_SOURCE
            "${CMAKE_CURRENT_BINARY_DIR}/behavior-block-public-headers/${BML_BEHAVIOR_BLOCK_HEADER_STEM}.cpp")
    file(WRITE "${BML_BEHAVIOR_BLOCK_HEADER_SOURCE}"
            "#include <${BML_BEHAVIOR_BLOCK_HEADER}>\n")
    list(APPEND BML_BEHAVIOR_BLOCK_HEADER_COMPILE_SOURCES
            "${BML_BEHAVIOR_BLOCK_HEADER_SOURCE}")
endforeach()
set(BML_BEHAVIOR_BLOCK_WINDOWS_FIRST_SOURCE
        "${CMAKE_CURRENT_BINARY_DIR}/behavior-block-public-headers/WindowsFirst.cpp")
file(WRITE "${BML_BEHAVIOR_BLOCK_WINDOWS_FIRST_SOURCE}"
        "#ifdef _WIN32\n#include <Windows.h>\n#endif\n#include <BML/Behavior/Blocks.hpp>\n")
list(APPEND BML_BEHAVIOR_BLOCK_HEADER_COMPILE_SOURCES
        "${BML_BEHAVIOR_BLOCK_WINDOWS_FIRST_SOURCE}")
add_library(BehaviorBlockHeadersCompile OBJECT
        ${BML_BEHAVIOR_BLOCK_HEADER_COMPILE_SOURCES})
target_include_directories(BehaviorBlockHeadersCompile PRIVATE
        "${BML_INCLUDE_DIR}")
target_link_libraries(BehaviorBlockHeadersCompile PRIVATE
        CK2 VxMath)
target_compile_definitions(BehaviorBlockHeadersCompile PRIVATE "BML_EXPORTS")
set_target_properties(BehaviorBlockHeadersCompile PROPERTIES FOLDER "Tests")
set_property(TARGET BehaviorBlockHeadersCompile PROPERTY CXX_STANDARD 17)

add_executable(BmlCAbiLinkTest BmlCAbiLinkTest.c)
target_compile_features(BmlCAbiLinkTest PRIVATE c_std_11)
target_link_libraries(BmlCAbiLinkTest PRIVATE BML::BML)
set_target_properties(BmlCAbiLinkTest PROPERTIES
        FOLDER "Tests"
        LINKER_LANGUAGE C)
if (NOT WIN32)
    set(_bml_c_abi_rpaths "$<TARGET_FILE_DIR:BML>")
    if (TARGET CK2)
        list(APPEND _bml_c_abi_rpaths "$<TARGET_FILE_DIR:CK2>")
    endif ()
    if (TARGET VxMath)
        list(APPEND _bml_c_abi_rpaths "$<TARGET_FILE_DIR:VxMath>")
    endif ()
    if (BML_RUNTIME_SDL AND TARGET SDL3::SDL3)
        list(APPEND _bml_c_abi_rpaths "$<TARGET_FILE_DIR:SDL3::SDL3>")
    endif ()
    set_target_properties(BmlCAbiLinkTest PROPERTIES BUILD_RPATH "${_bml_c_abi_rpaths}")
endif ()
add_test(NAME BmlCAbiLinkTest COMMAND $<TARGET_FILE:BmlCAbiLinkTest>)
set_tests_properties(BmlCAbiLinkTest PROPERTIES LABELS "abi")
if (WIN32)
    set(_bml_c_abi_path_mods "PATH=path_list_prepend:$<TARGET_FILE_DIR:BML>")
    if (TARGET CK2)
        list(APPEND _bml_c_abi_path_mods "PATH=path_list_prepend:$<TARGET_FILE_DIR:CK2>")
    endif ()
    if (TARGET VxMath)
        list(APPEND _bml_c_abi_path_mods "PATH=path_list_prepend:$<TARGET_FILE_DIR:VxMath>")
    endif ()
    if (BML_RUNTIME_SDL AND TARGET SDL3::SDL3)
        list(APPEND _bml_c_abi_path_mods "PATH=path_list_prepend:$<TARGET_FILE_DIR:SDL3::SDL3>")
    endif ()
    set_tests_properties(BmlCAbiLinkTest PROPERTIES
            ENVIRONMENT_MODIFICATION "${_bml_c_abi_path_mods}")
endif ()

set(_bml_export_abi_args
        --binary "$<TARGET_FILE:BML>"
        --header "${BML_INCLUDE_DIR}/BML/BML.h")
if (MSVC AND EXISTS "${BML_DUMPBIN}")
    list(APPEND _bml_export_abi_args
            --dumpbin "${BML_DUMPBIN}"
            --import-lib "$<TARGET_LINKER_FILE:BML>")
endif ()
add_test(
        NAME BmlExportAbiTest
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/BmlExportAbiTest.py"
        ${_bml_export_abi_args}
)
set_tests_properties(BmlExportAbiTest PROPERTIES LABELS "abi")

if (MSVC AND EXISTS "${BML_DUMPBIN}")
    add_test(
            NAME ImcDllExportAbiTest
            COMMAND "${CMAKE_COMMAND}"
            "-DDUMPBIN=${BML_DUMPBIN}"
            "-DBINARY=$<TARGET_FILE:BML>"
            "-P" "${CMAKE_CURRENT_SOURCE_DIR}/ImcDllExportAbiTest.cmake"
    )
    set_tests_properties(ImcDllExportAbiTest PROPERTIES LABELS "imc;abi")

    add_test(
            NAME InterfaceDllExportAbiTest
            COMMAND "${CMAKE_COMMAND}"
            "-DDUMPBIN=${BML_DUMPBIN}"
            "-DBINARY=$<TARGET_FILE:BML>"
            "-P" "${CMAKE_CURRENT_SOURCE_DIR}/InterfaceDllExportAbiTest.cmake"
    )
    set_tests_properties(InterfaceDllExportAbiTest PROPERTIES
            LABELS "interface;abi")
endif ()
