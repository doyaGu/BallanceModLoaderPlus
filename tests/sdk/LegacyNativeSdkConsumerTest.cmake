foreach(required_variable
        CMAKE_EXECUTABLE
        PYTHON_EXECUTABLE
        SOURCE_ROOT
        WORK_ROOT
        GENERATOR
        CONFIGURATION
        VIRTOOLS_SDK_PATH
        DUMPBIN)
    if(NOT DEFINED ${required_variable} OR "${${required_variable}}" STREQUAL "")
        message(FATAL_ERROR
                "Legacy native SDK consumer test needs ${required_variable}.")
    endif()
endforeach()

# Visual Studio generators locate the toolchain themselves. Ninja and Makefile
# generators invoke cl.exe directly and need the search paths that vcvarsall
# exports, so without them the consumer configure fails while detecting the
# compiler and reports nothing about the packaged SDK.
if(NOT GENERATOR MATCHES "^Visual Studio" AND "$ENV{INCLUDE}" STREQUAL "")
    message(STATUS
            "BML_TEST_SKIPPED: the ${GENERATOR} generator needs an MSVC "
            "developer environment; INCLUDE is not set.")
    return()
endif()

set(use_sdk_archive FALSE)
if(DEFINED SDK_ARCHIVE AND NOT "${SDK_ARCHIVE}" STREQUAL "")
    set(use_sdk_archive TRUE)
elseif(NOT DEFINED MAIN_BUILD_DIR OR "${MAIN_BUILD_DIR}" STREQUAL "")
    message(FATAL_ERROR
            "Legacy native SDK consumer test needs MAIN_BUILD_DIR or SDK_ARCHIVE.")
endif()

foreach(required_path
        CMAKE_EXECUTABLE
        PYTHON_EXECUTABLE
        SOURCE_ROOT
        VIRTOOLS_SDK_PATH
        DUMPBIN)
    if(NOT EXISTS "${${required_path}}")
        message(FATAL_ERROR
                "Legacy native SDK consumer test path does not exist: "
                "${required_path}=${${required_path}}")
    endif()
endforeach()

if(use_sdk_archive)
    if(NOT EXISTS "${SDK_ARCHIVE}")
        message(FATAL_ERROR
                "Legacy native SDK consumer archive does not exist: ${SDK_ARCHIVE}")
    endif()
elseif(NOT EXISTS "${MAIN_BUILD_DIR}")
    message(FATAL_ERROR
            "Legacy native SDK consumer main build directory does not exist: "
            "${MAIN_BUILD_DIR}")
endif()

get_filename_component(source_root "${SOURCE_ROOT}" ABSOLUTE)
get_filename_component(work_root "${WORK_ROOT}" ABSOLUTE)
file(TO_CMAKE_PATH "${source_root}" source_root)
file(TO_CMAKE_PATH "${work_root}" work_root)
if(use_sdk_archive)
    set(work_root_guard "${source_root}")
else()
    get_filename_component(main_build_dir "${MAIN_BUILD_DIR}" ABSOLUTE)
    file(TO_CMAKE_PATH "${main_build_dir}" main_build_dir)
    set(work_root_guard "${main_build_dir}")
endif()
set(work_root_guard_prefix "${work_root_guard}/")
string(FIND "${work_root}/" "${work_root_guard_prefix}" work_root_prefix)
if(NOT work_root_prefix EQUAL 0 OR work_root STREQUAL work_root_guard)
    message(FATAL_ERROR
            "Legacy native SDK consumer work root must be inside the main build "
            "or source directory: ${work_root}")
endif()

file(REMOVE_RECURSE "${work_root}")
set(install_root "${work_root}/install")
set(consumer_build_dir "${work_root}/build")
set(consumer_modloader_dir "${work_root}/game/ModLoader")

if(use_sdk_archive)
    file(MAKE_DIRECTORY "${install_root}")
    execute_process(
        COMMAND "${CMAKE_EXECUTABLE}" -E tar xvf "${SDK_ARCHIVE}"
        WORKING_DIRECTORY "${install_root}"
        RESULT_VARIABLE extract_status
        OUTPUT_VARIABLE extract_output
        ERROR_VARIABLE extract_error
    )
    if(NOT extract_status EQUAL 0)
        message(FATAL_ERROR
                "Failed to extract the release SDK archive.\n"
                "${extract_output}${extract_error}")
    endif()
else()
    execute_process(
        COMMAND "${CMAKE_EXECUTABLE}" --install "${main_build_dir}"
                --prefix "${install_root}" --config "${CONFIGURATION}"
        RESULT_VARIABLE install_status
        OUTPUT_VARIABLE install_output
        ERROR_VARIABLE install_error
    )
    if(NOT install_status EQUAL 0)
        message(FATAL_ERROR
                "Failed to install the SDK for its legacy native consumer.\n"
                "${install_output}${install_error}")
    endif()
endif()

set(native_template "${install_root}/templates/native-mod-template")
set(native_scaffolder "${install_root}/scripts/bml.py")
set(consumer_source_dir "${work_root}/NativeQuickStartMod")
foreach(required_sdk_path
        "${install_root}/lib/cmake/BML/BMLConfig.cmake"
        "${install_root}/lib/BMLPlus.lib"
        "${native_template}/CMakeLists.txt"
        "${native_template}/src/HelloMod.cpp"
        "${native_scaffolder}")
    if(NOT EXISTS "${required_sdk_path}")
        message(FATAL_ERROR
                "Legacy native SDK consumer input is incomplete: ${required_sdk_path}")
    endif()
endforeach()

execute_process(
    COMMAND "${PYTHON_EXECUTABLE}" "${native_scaffolder}" new native "sdk.quick-start"
            --name "SDK Quick Start"
            --author "SDK Test"
            --destination "${consumer_source_dir}"
    RESULT_VARIABLE native_scaffold_status
    OUTPUT_VARIABLE native_scaffold_output
    ERROR_VARIABLE native_scaffold_error
)
if(NOT native_scaffold_status EQUAL 0 OR
   NOT EXISTS "${consumer_source_dir}/src/QuickStartMod.cpp")
    message(FATAL_ERROR
            "The installed SDK could not create a native Mod.\n"
            "${native_scaffold_output}${native_scaffold_error}")
endif()

file(READ "${consumer_source_dir}/src/QuickStartMod.cpp" generated_native_source)

# Compile real slices of the installed C++ facades from outside the BML source
# tree. These functions are deliberately not called by the template Mod: this
# test proves that the installed headers and import library are sufficient for
# authoring, while the Player probes exercise the live paths.
set(public_facade_probe [=[
#include <BML/Behavior.hpp>
#include <BML/BB/Logics.hpp>
#include <BML/Command.hpp>
#include <BML/Imc.hpp>
#include <BML/DataShare.hpp>
#include <BML/Interface.hpp>
#include <BML/ModMenu.hpp>
#include <BML/ModInterface.hpp>
#include <imgui.h>

#include <type_traits>

namespace {
static_assert(sizeof(ImWchar) == sizeof(ImWchar32),
              "The installed BML target must propagate its ImGui codepoint ABI");
#ifndef IMGUI_USE_BGRA_PACKED_COLOR
#error "The installed BML target must propagate its ImGui packed-color ABI"
#endif

struct InstalledInterface {
    BML_InterfaceHeader Header;
    int(BML_CDECL *Read)(int input, int *outValue);
};
BML_DECLARE_INTERFACE_TRAITS(InstalledTraits, InstalledInterface,
                             "test.installed.interface", 1, Read);
int BML_CDECL ReadInstalledValue(int input, int *outValue) {
    if (!outValue) return BML_ERROR_INVALID_PARAMETER;
    *outValue = input;
    return BML_OK;
}
constexpr auto kInstalledInterface =
    BML::Interfaces::MakeInterface<InstalledTraits>(0, &ReadInstalledValue);

void BML_CDECL ReceiveInstalledValue(
    const char *, const void *, std::size_t, void *) {}

void BML_CDECL ReleaseInstalledValue(const char *, void *) {}

int ExecuteInstalledCommand(const BML::Command::Invocation &invocation) {
    return invocation.Write("installed") == BML_OK
        ? BML_COMMAND_STATUS_SUCCESS
        : BML_COMMAND_STATUS_FAILURE;
}

class InstalledPage final : public BML::ModMenu::Page {
public:
    InstalledPage() : Page("installed", "Installed SDK") {}

protected:
    BML::ModMenu::PageAction OnFrame() override {
        return BML::ModMenu::PageAction::None();
    }
};

static_assert(std::is_move_constructible_v<BML::Patch>);
static_assert(!std::is_copy_constructible_v<BML::Patch>);
static_assert(std::is_copy_constructible_v<BML::Block>);
static_assert(std::is_move_constructible_v<BML::Interfaces::Publication<InstalledTraits>>);
static_assert(!std::is_copy_constructible_v<BML::Interfaces::Publication<InstalledTraits>>);
static_assert(!std::is_copy_constructible_v<BML::Interfaces::RequiredInterface<InstalledTraits>>);
static_assert(std::is_copy_constructible_v<BML::DataShare>);
static_assert(std::is_move_constructible_v<BML::DataShare>);
static_assert(!std::is_copy_constructible_v<BML::DataShareRequest>);
static_assert(std::is_move_constructible_v<BML::DataShareRequest>);
static_assert(!std::is_copy_constructible_v<BML::Command::Registration>);
static_assert(!std::is_move_constructible_v<InstalledPage>);

[[maybe_unused]] void CompileBehaviorAuthoringSurface(IMod &mod) {
    BML::Context context(&mod);
    const auto *imc = BML::FindInterface<BML_Imc>(BML_IMC_INTERFACE_ID, BML_IMC_INTERFACE_MAJOR);
    BML_ImcClient client = nullptr;
    if (imc && imc->OpenClient(context.Handle(), &client) == BML_OK)
        (void) BML_Imc_CloseClient(client);
    const auto service = context.Behavior();
    auto block = BML::Block({0x12345678u, 0x9abcdef0u}).Pin("Value", 2.0f);
    (void) service.Validate(block);
    (void) service.Start(block);
    (void) service.Spawn(block);
    (void) service.Call(BML::BB::PerSecond(1.0f));
    (void) context.Reference(1);
}

[[maybe_unused]] void CompileInterfaceAuthoringSurface(IMod &mod) {
    BML::Interfaces::Publication<InstalledTraits> publication;
    BML::Interfaces::Reference<InstalledTraits> reference;
    BML::Interfaces::RequiredInterface<InstalledTraits> required(
        mod, "InstalledProvider", BMLVersion(1, 0, 0));
    BML::Interfaces::OptionalInterface<InstalledTraits> optional(mod, "OptionalProvider");
    (void)publication.Open(kInstalledInterface);
    (void)reference.Open();
    (void)required.Open();
    (void)optional.Open();
}

[[maybe_unused]] void CompileInstalledFacadeSurface() {
    BML::DataShare share("installed-sdk");
    const char value[] = "value";
    (void) share.Set("key", value, sizeof(value));
    BML::DataShareRequest request = share.Request(
        "pending", &ReceiveInstalledValue, nullptr, &ReleaseInstalledValue);
    (void) request.Cancel();

    BML::Command::Definition definition;
    definition.Name = "installed";
    BML::Command::Registration command;
    (void) command.Register(definition, &ExecuteInstalledCommand);
    (void) command.Unregister();

    InstalledPage page;
    (void) page.Register();
    (void) page.Unregister();
}
} // namespace

]=])
string(PREPEND generated_native_source "${public_facade_probe}")
file(WRITE "${consumer_source_dir}/src/QuickStartMod.cpp"
     "${generated_native_source}")

# The installed headers must keep their x86 ABI even when the consumer changes
# MSVC's default calling convention and packing.
file(APPEND "${consumer_source_dir}/CMakeLists.txt" [=[

if(MSVC)
    target_compile_options(QuickStartMod PRIVATE /Gz /Zp1)

    # Winspool defines AddPort after windows.h. Both that name and the SDK
    # table member must work regardless of which header appears first.
    enable_language(C)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/port.c" "
#include <BML/Behavior.h>
#include <windows.h>
#include <winspool.h>
int has_port(const BML_BehaviorInterface *t) { return t->AddGraphPort != NULL; }
")
    add_library(PortC OBJECT "${CMAKE_CURRENT_BINARY_DIR}/port.c")
    target_link_libraries(PortC PRIVATE BML::BML)
    foreach(order IN ITEMS WindowsFirst WindowsBetween WindowsLast)
        file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${order}.cpp" "
#ifdef WindowsBetween
#include <BML/Behavior.h>
#endif
#ifdef WindowsLast
#include <BML/Behavior.hpp>
#endif
#include <windows.h>
#include <winspool.h>
#include <BML/Behavior.hpp>
static_assert(sizeof(&AddPort) == sizeof(void *));
static_assert(offsetof(BML_BehaviorInterface, AddGraphPort) == 240);
")
        add_library(${order} OBJECT "${CMAKE_CURRENT_BINARY_DIR}/${order}.cpp")
        target_link_libraries(${order} PRIVATE BML::BML)
        target_compile_definitions(${order} PRIVATE ${order})
    endforeach()
endif()
]=])

foreach(required_fragment
        "return \"sdk.quick-start\";"
        "return \"SDK Quick Start\";"
        "return \"SDK Test\";")
    string(FIND "${generated_native_source}" "${required_fragment}" fragment_index)
    if(fragment_index EQUAL -1)
        message(FATAL_ERROR
                "The generated native Mod is missing ${required_fragment}.")
    endif()
endforeach()

set(configure_command
        "${CMAKE_EXECUTABLE}"
        -S "${consumer_source_dir}"
        -B "${consumer_build_dir}"
        -G "${GENERATOR}")
if(DEFINED GENERATOR_PLATFORM AND NOT "${GENERATOR_PLATFORM}" STREQUAL "")
    list(APPEND configure_command -A "${GENERATOR_PLATFORM}")
endif()
if(DEFINED CXX_COMPILER AND NOT "${CXX_COMPILER}" STREQUAL "")
    list(APPEND configure_command "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
endif()
list(APPEND configure_command
        "-DCMAKE_BUILD_TYPE=${CONFIGURATION}"
        "-DBML_DIR=${install_root}/lib/cmake/BML"
        "-DVIRTOOLS_SDK_PATH=${VIRTOOLS_SDK_PATH}"
        -DCMAKE_FIND_USE_PACKAGE_REGISTRY=FALSE
        -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=FALSE)

execute_process(
    COMMAND ${configure_command}
    RESULT_VARIABLE configure_status
    OUTPUT_VARIABLE configure_output
    ERROR_VARIABLE configure_error
)
if(NOT configure_status EQUAL 0)
    message(FATAL_ERROR
            "The installed SDK could not configure its generated native Mod.\n"
            "${configure_output}${configure_error}")
endif()

execute_process(
    COMMAND "${CMAKE_EXECUTABLE}" --build "${consumer_build_dir}"
            --config "${CONFIGURATION}"
    RESULT_VARIABLE build_status
    OUTPUT_VARIABLE build_output
    ERROR_VARIABLE build_error
)
if(NOT build_status EQUAL 0)
    message(FATAL_ERROR
            "The installed SDK could not build its generated native Mod.\n"
            "${build_output}${build_error}")
endif()

execute_process(
    COMMAND "${CMAKE_EXECUTABLE}" --install "${consumer_build_dir}"
            --prefix "${consumer_modloader_dir}" --config "${CONFIGURATION}"
    RESULT_VARIABLE consumer_install_status
    OUTPUT_VARIABLE consumer_install_output
    ERROR_VARIABLE consumer_install_error
)
if(NOT consumer_install_status EQUAL 0)
    message(FATAL_ERROR
            "The installed SDK could not install its generated native Mod.\n"
            "${consumer_install_output}${consumer_install_error}")
endif()

set(installed_mod "${consumer_modloader_dir}/Mods/QuickStartMod.bmodp")
if(NOT EXISTS "${installed_mod}")
    message(FATAL_ERROR
            "The generated native Mod install rule did not produce: ${installed_mod}")
endif()

file(GLOB_RECURSE mod_candidates LIST_DIRECTORIES FALSE
        "${consumer_build_dir}/QuickStartMod.bmodp"
        "${consumer_build_dir}/*/QuickStartMod.bmodp")
list(REMOVE_DUPLICATES mod_candidates)
list(LENGTH mod_candidates mod_count)
if(NOT mod_count EQUAL 1)
    message(FATAL_ERROR
            "Expected one QuickStartMod.bmodp from the installed SDK consumer build, "
            "found ${mod_count}: ${mod_candidates}")
endif()
list(GET mod_candidates 0 mod_binary)

execute_process(
    COMMAND "${DUMPBIN}" /exports "${mod_binary}"
    RESULT_VARIABLE dumpbin_status
    OUTPUT_VARIABLE exports
    ERROR_VARIABLE dumpbin_error
)
if(NOT dumpbin_status EQUAL 0)
    message(FATAL_ERROR "dumpbin /exports failed: ${dumpbin_error}")
endif()

set(found_entry FALSE)
set(found_exit FALSE)
string(REGEX MATCHALL "[^\r\n]+" export_lines "${exports}")
foreach(export_line IN LISTS export_lines)
    if(export_line MATCHES
            "^[ \t]*[0-9]+[ \t]+[0-9A-F]+[ \t]+[0-9A-F]+[ \t]+BMLEntry([ \t=]|$)")
        set(found_entry TRUE)
    elseif(export_line MATCHES
            "^[ \t]*[0-9]+[ \t]+[0-9A-F]+[ \t]+[0-9A-F]+[ \t]+BMLExit([ \t=]|$)")
        set(found_exit TRUE)
    endif()
endforeach()

if(NOT found_entry OR NOT found_exit)
    message(FATAL_ERROR
            "The native Mod template does not expose the required loader entry "
            "points. BMLEntry=${found_entry}, BMLExit=${found_exit}\n${exports}")
endif()

set(script_template "${install_root}/templates/script-mod-template")
set(script_workflow "${install_root}/scripts/bml.py")

set(validated_script_tooling FALSE)
if(EXISTS "${script_template}/HelloScript.mod.as")
    if(NOT EXISTS "${script_workflow}")
        message(FATAL_ERROR
                "The installed SDK has Script Mod authoring assets but no Developer Workflow: "
                "${script_workflow}")
    endif()
    set(validated_script_tooling TRUE)
    set(script_package_source "${work_root}/QuickStartMod")
    file(REMOVE_RECURSE "${script_package_source}")
    execute_process(
        COMMAND "${PYTHON_EXECUTABLE}" "${script_workflow}" new script
                "sdk.quick-start"
                --name "SDK Quick Start"
                --author "SDK Test"
                --destination "${script_package_source}"
        RESULT_VARIABLE script_scaffold_status
        OUTPUT_VARIABLE script_scaffold_output
        ERROR_VARIABLE script_scaffold_error
    )
    if(NOT script_scaffold_status EQUAL 0 OR
       NOT EXISTS "${script_package_source}/QuickStartMod.mod.as")
        message(FATAL_ERROR
                "The installed SDK could not create a script Mod.\n"
                "${script_scaffold_output}${script_scaffold_error}")
    endif()

    file(READ "${script_package_source}/QuickStartMod.mod.as" generated_script)
    foreach(required_fragment
            "id=\"sdk.quick-start\""
            "name=\"SDK Quick Start\""
            "author=\"SDK Test\""
            "class QuickStartMod")
        string(FIND "${generated_script}" "${required_fragment}" fragment_index)
        if(fragment_index EQUAL -1)
            message(FATAL_ERROR
                    "The generated script Mod is missing ${required_fragment}.")
        endif()
    endforeach()

    file(MAKE_DIRECTORY
            "${script_package_source}/.vscode"
            "${script_package_source}/dist")
    file(WRITE "${script_package_source}/.vscode/settings.json" "{}\n")
    file(WRITE "${script_package_source}/as.predefined" "editor declarations\n")
    file(WRITE "${script_package_source}/dist/stale.zip" "old package\n")
    set(script_package "${script_package_source}/dist/QuickStartMod.zip")
    execute_process(
        COMMAND "${PYTHON_EXECUTABLE}" "${script_package_source}/bml.py"
                pack --force
        WORKING_DIRECTORY "${script_package_source}"
        RESULT_VARIABLE script_pack_status
        OUTPUT_VARIABLE script_pack_output
        ERROR_VARIABLE script_pack_error
    )
    if(NOT script_pack_status EQUAL 0 OR NOT EXISTS "${script_package}")
        message(FATAL_ERROR
                "The installed SDK could not package its generated script Mod.\n"
                "${script_pack_output}${script_pack_error}")
    endif()

    execute_process(
        COMMAND "${CMAKE_EXECUTABLE}" -E tar tf "${script_package}"
        RESULT_VARIABLE script_list_status
        OUTPUT_VARIABLE script_package_entries_text
        ERROR_VARIABLE script_list_error
    )
    if(NOT script_list_status EQUAL 0)
        message(FATAL_ERROR
                "The packaged script Mod archive could not be inspected.\n"
                "${script_list_error}")
    endif()
    string(REPLACE "\r\n" "\n" script_package_entries_text "${script_package_entries_text}")
    string(REPLACE "\r" "\n" script_package_entries_text "${script_package_entries_text}")
    string(REPLACE "\n" ";" script_package_entries "${script_package_entries_text}")
    list(FILTER script_package_entries EXCLUDE REGEX "^$")

    foreach(required_entry
            "QuickStartMod.mod.as")
        list(FIND script_package_entries "${required_entry}" required_entry_index)
        if(required_entry_index EQUAL -1)
            message(FATAL_ERROR
                    "The packaged script Mod is missing ${required_entry}: "
                    "${script_package_entries}")
        endif()
    endforeach()

    foreach(excluded_entry
            ".vscode/settings.json"
            "as.predefined"
            "dist/stale.zip")
        list(FIND script_package_entries "${excluded_entry}" excluded_entry_index)
        if(NOT excluded_entry_index EQUAL -1)
            message(FATAL_ERROR
                    "The packaged script Mod contains development-only file "
                    "${excluded_entry}: ${script_package_entries}")
        endif()
    endforeach()

    set(script_entry_count 0)
    foreach(package_entry IN LISTS script_package_entries)
        if(package_entry MATCHES "\\.mod\\.as$")
            math(EXPR script_entry_count "${script_entry_count} + 1")
        endif()
    endforeach()
    if(NOT script_entry_count EQUAL 1)
        message(FATAL_ERROR
                "Expected one script Mod entry in the packaged SDK consumer "
                "archive, found ${script_entry_count}: ${script_package_entries}")
    endif()
endif()

if(use_sdk_archive)
    set(sdk_input_label "SDK archive")
else()
    set(sdk_input_label "installed SDK")
endif()
if(validated_script_tooling)
    set(script_validation_label " and script Mod tooling")
else()
    set(script_validation_label "")
endif()
message(STATUS
        "Verified the ${sdk_input_label} with QuickStartMod.bmodp and its "
        "BMLEntry/BMLExit exports${script_validation_label}.")
