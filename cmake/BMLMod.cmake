include_guard(GLOBAL)

function(bml_add_mod TARGET_NAME)
    if ("${TARGET_NAME}" STREQUAL "")
        message(FATAL_ERROR "bml_add_mod requires a target name")
    endif ()
    if (TARGET "${TARGET_NAME}")
        message(FATAL_ERROR "bml_add_mod target already exists: ${TARGET_NAME}")
    endif ()
    if (ARGC LESS 2)
        message(FATAL_ERROR "bml_add_mod(${TARGET_NAME}) requires at least one source file")
    endif ()
    if(NOT CMAKE_SIZEOF_VOID_P EQUAL BML_SDK_POINTER_SIZE OR
       NOT CMAKE_SYSTEM_NAME STREQUAL BML_SDK_SYSTEM_NAME)
        message(FATAL_ERROR "The Mod target does not match this BML SDK platform/word size")
    endif()
    set(_bml_mod_arch "${CMAKE_SYSTEM_PROCESSOR}")
    if(CMAKE_OSX_ARCHITECTURES)
        set(_bml_mod_arch "${CMAKE_OSX_ARCHITECTURES}")
    elseif(CMAKE_GENERATOR_PLATFORM)
        set(_bml_mod_arch "${CMAKE_GENERATOR_PLATFORM}")
    elseif(CMAKE_CXX_COMPILER_ARCHITECTURE_ID)
        set(_bml_mod_arch "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
    endif()
    string(TOLOWER "${_bml_mod_arch}" _bml_mod_arch)
    if(_bml_mod_arch MATCHES "^(aarch64|arm64)$")
        set(_bml_mod_arch arm64)
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 4 AND _bml_mod_arch MATCHES "^(x86|win32|i[3-6]86|amd64|x86_64)$")
        set(_bml_mod_arch x86)
    elseif(_bml_mod_arch MATCHES "^(x64|amd64|x86_64)$")
        set(_bml_mod_arch x64)
    endif()
    if(NOT _bml_mod_arch STREQUAL BML_TARGET_ARCH)
        message(FATAL_ERROR "The Mod architecture ${_bml_mod_arch} does not match this BML SDK (${BML_TARGET_ARCH}); build one architecture per SDK")
    endif()
    add_library("${TARGET_NAME}" MODULE ${ARGN})
    target_link_libraries("${TARGET_NAME}" PRIVATE BML::BML)
    if(CMAKE_CXX_COMPILER_LOADED)
        target_compile_features("${TARGET_NAME}" PRIVATE cxx_std_20)
    endif()
    if(CMAKE_C_COMPILER_LOADED)
        target_compile_features("${TARGET_NAME}" PRIVATE c_std_11)
    endif()
    if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC" OR CMAKE_C_SIMULATE_ID STREQUAL "MSVC")
        if(CMAKE_SIZEOF_VOID_P EQUAL 4)
            # BML_MOD_ENTRY exports the undecorated name. Require its x86
            # COFF symbol too, so a malformed Mod fails at link time.
            target_link_options("${TARGET_NAME}" PRIVATE "/INCLUDE:_BML_GetModInterface")
        else()
            target_link_options("${TARGET_NAME}" PRIVATE "/EXPORT:BML_GetModInterface")
        endif()
    elseif(WIN32)
        set(_bml_exports "${CMAKE_CURRENT_BINARY_DIR}/${TARGET_NAME}-entry.def")
        file(GENERATE OUTPUT "${_bml_exports}" CONTENT "EXPORTS\n  BML_GetModInterface\n")
        target_sources("${TARGET_NAME}" PRIVATE "${_bml_exports}")
        if(CMAKE_SIZEOF_VOID_P EQUAL 4)
            target_link_options("${TARGET_NAME}" PRIVATE "LINKER:-u,_BML_ModAbiMetadata")
        else()
            target_link_options("${TARGET_NAME}" PRIVATE "LINKER:-u,BML_ModAbiMetadata")
        endif()
    endif()
    set_target_properties("${TARGET_NAME}" PROPERTIES
            CXX_EXTENSIONS OFF
            C_VISIBILITY_PRESET hidden
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN TRUE
            PREFIX ""
            SUFFIX ".bmodp"
            BML_MOD_PACKAGE_NAME "${TARGET_NAME}.bmodp"
            FOLDER "Mods"
    )
    string(REGEX REPLACE "}$" "" _bml_mod_abi "${BML_ABI_JSON}")
    set(_bml_engine_requirement "$<TARGET_PROPERTY:${TARGET_NAME},BML_ENGINE_ABI>")
    set(_bml_imgui_requirement "$<TARGET_PROPERTY:${TARGET_NAME},BML_IMGUI_ABI>")
    string(APPEND _bml_mod_abi ",\"extensions\":{$<$<BOOL:${_bml_engine_requirement}>:\"engine\":\"${_bml_engine_requirement}-$<CONFIG>\">$<$<AND:$<BOOL:${_bml_engine_requirement}>,$<BOOL:${_bml_imgui_requirement}>>:,>$<$<BOOL:${_bml_imgui_requirement}>:\"imgui\":\"${_bml_imgui_requirement}-$<CONFIG>\">}}")
    string(REPLACE "\\" "\\\\" _bml_mod_abi_c "${_bml_mod_abi}")
    string(REPLACE "\"" "\\\"" _bml_mod_abi_c "${_bml_mod_abi_c}")
    set(_bml_abi_header_dir "${CMAKE_CURRENT_BINARY_DIR}/bml-abi/cfg-$<CONFIG>")
    file(GENERATE OUTPUT "${_bml_abi_header_dir}/${TARGET_NAME}.bmlabi.h"
            CONTENT "#define BML_ABI_JSON_LITERAL \"${_bml_mod_abi_c}\"\n")
    if(CMAKE_C_COMPILER_LOADED)
        set(_bml_abi_ext "c")
    else()
        set(_bml_abi_ext "cpp")
    endif()
    set(_bml_abi_source "${CMAKE_CURRENT_BINARY_DIR}/bml-abi/${TARGET_NAME}.bmlabi.${_bml_abi_ext}")
    file(CONFIGURE OUTPUT "${_bml_abi_source}" CONTENT "#include <stdint.h>
#include \"@TARGET_NAME@.bmlabi.h\"

#if defined(_MSC_VER)
#pragma section(\".bmlabi\", read)
#define BML_ABI_SECTION __declspec(allocate(\".bmlabi\"))
#if defined(_M_IX86)
#pragma comment(linker, \"/INCLUDE:_BML_ModAbiMetadata\")
#else
#pragma comment(linker, \"/INCLUDE:BML_ModAbiMetadata\")
#endif
#elif defined(__APPLE__)
#define BML_ABI_SECTION __attribute__((section(\"__TEXT,__bmlabi\"), used))
#elif defined(__GNUC__) || defined(__clang__)
#if defined(__ELF__) && defined(__has_attribute)
#if __has_attribute(retain)
#define BML_ABI_SECTION __attribute__((section(\".bmlabi\"), used, retain))
#else
#define BML_ABI_SECTION __attribute__((section(\".bmlabi\"), used))
#endif
#else
#define BML_ABI_SECTION __attribute__((section(\".bmlabi\"), used))
#endif
#else
#error \"Unsupported compiler for embedded BML ABI metadata\"
#endif

#ifdef __cplusplus
extern \"C\" {
#endif

typedef struct BML_EmbeddedAbiRecord {
    unsigned char magic[8];
    uint32_t length;
    uint32_t reserved;
    char json[sizeof(BML_ABI_JSON_LITERAL)];
} BML_EmbeddedAbiRecord;

extern const BML_EmbeddedAbiRecord BML_ModAbiMetadata;
BML_ABI_SECTION const BML_EmbeddedAbiRecord BML_ModAbiMetadata = {
    {0x42u, 0x4Du, 0x4Cu, 0x41u, 0x42u, 0x49u, 0x00u, 0x01u},
    (uint32_t)(sizeof(BML_ABI_JSON_LITERAL) - 1u),
    0u,
    BML_ABI_JSON_LITERAL
};

#ifdef __cplusplus
}
#endif
" @ONLY)
    target_include_directories("${TARGET_NAME}" PRIVATE "${_bml_abi_header_dir}")
    target_sources("${TARGET_NAME}" PRIVATE "${_bml_abi_source}")
    # Modules run inside Player. Use its layout from the first link, so
    # repeated installs do not edit an already-relocated Mach-O in place.
    set_target_properties("${TARGET_NAME}" PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE)
    if(APPLE)
        target_link_options("${TARGET_NAME}" PRIVATE "LINKER:-u,_BML_GetModInterface" "LINKER:-u,_BML_ModAbiMetadata")
        if(CMAKE_VERSION VERSION_LESS 3.19)
            message(FATAL_ERROR "Building macOS SDL Mods requires CMake 3.19 or newer")
        endif()
        set_target_properties("${TARGET_NAME}" PROPERTIES INSTALL_RPATH "@loader_path/../../Managers;@loader_path/../../Bin;@loader_path/../..")
        # A development SDL may have an absolute install name. RPATH alone
        # cannot override it: bind the finished Mod to Player's SDL instead.
        set(_bml_finalize_mod "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/FinalizeSdlMod.cmake")
        set_property(TARGET "${TARGET_NAME}" APPEND PROPERTY LINK_DEPENDS "${_bml_finalize_mod}")
        target_link_options("${TARGET_NAME}" PRIVATE "LINKER:-headerpad_max_install_names")
        add_custom_command(TARGET "${TARGET_NAME}" POST_BUILD
            COMMAND "${CMAKE_COMMAND}" "-DBML_MOD_FILE=$<TARGET_FILE:${TARGET_NAME}>"
                -P "${_bml_finalize_mod}"
            COMMENT "Binding ${TARGET_NAME} to Player's SDL"
            VERBATIM)
    elseif(UNIX)
        target_link_options("${TARGET_NAME}" PRIVATE "LINKER:--undefined=BML_GetModInterface" "LINKER:--undefined=BML_ModAbiMetadata" "LINKER:--no-undefined")
        set_target_properties("${TARGET_NAME}" PROPERTIES INSTALL_RPATH "$ORIGIN/../../Managers;$ORIGIN/../../Bin;$ORIGIN/../../lib;$ORIGIN/../..")
    endif()

endfunction()

function(bml_install_mod TARGET_NAME)
    if (NOT TARGET "${TARGET_NAME}")
        message(FATAL_ERROR "bml_install_mod target does not exist: ${TARGET_NAME}")
    endif ()

    install(TARGETS "${TARGET_NAME}" RUNTIME DESTINATION Mods LIBRARY DESTINATION Mods)
endfunction()

# Follow private interface libraries too; extensions selected after bml_add_mod
# must participate in validation and in the generated descriptor.
function(_bml_uses_extension target extension output)
    set(_queue "${target}")
    set(_visited "")
    while(_queue)
        list(POP_FRONT _queue _item)
        if(_item MATCHES "BML::${extension}")
            set(${output} TRUE PARENT_SCOPE)
            return()
        endif()
        if(NOT TARGET "${_item}" OR _item IN_LIST _visited)
            continue()
        endif()
        list(APPEND _visited "${_item}")
        foreach(_property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
            get_target_property(_links "${_item}" "${_property}")
            if(_links)
                foreach(_link IN LISTS _links)
                    if(_link MATCHES "^\\$<LINK_ONLY:(.*)>$")
                        set(_link "${CMAKE_MATCH_1}")
                    endif()
                    list(APPEND _queue "${_link}")
                endforeach()
            endif()
        endforeach()
    endwhile()
    set(${output} FALSE PARENT_SCOPE)
endfunction()

function(_bml_sdk_targets directory output)
    get_property(_targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    get_property(_children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(_child IN LISTS _children)
        _bml_sdk_targets("${_child}" _nested)
        list(APPEND _targets ${_nested})
    endforeach()
    set(${output} "${_targets}" PARENT_SCOPE)
endfunction()

function(_bml_resolve_sdk_extensions)
    _bml_sdk_targets("${CMAKE_CURRENT_SOURCE_DIR}" _targets)
    set(_needs_engine FALSE)
    foreach(_target IN LISTS _targets)
        _bml_uses_extension("${_target}" Engine _engine)
        _bml_uses_extension("${_target}" ImGui _imgui)
        if(NOT _engine AND NOT _imgui)
            continue()
        endif()
        get_target_property(_compiler BML::BML BML_SDK_COMPILER_ID)
        get_target_property(_version BML::BML BML_SDK_COMPILER_VERSION)
        if(NOT CMAKE_CXX_COMPILER_ID STREQUAL _compiler OR NOT CMAKE_CXX_COMPILER_VERSION VERSION_EQUAL _version)
            message(FATAL_ERROR "${_target} uses BML C++ extensions and requires ${_compiler} ${_version}; core C API Mods do not have this restriction")
        endif()
        get_target_property(_runtime BML::BML BML_MSVC_RUNTIME_LIBRARY)
        if(_runtime)
            cmake_policy(GET CMP0091 _runtime_policy)
            if(NOT _runtime_policy STREQUAL "NEW")
                message(FATAL_ERROR "BML C++ extensions need policy CMP0091 set to NEW")
            endif()
            if(CMAKE_MSVC_RUNTIME_LIBRARY AND NOT CMAKE_MSVC_RUNTIME_LIBRARY STREQUAL _runtime)
                message(FATAL_ERROR "${_target} requires MSVC runtime ${_runtime} for its BML C++ extensions")
            endif()
            set_property(TARGET "${_target}" PROPERTY MSVC_RUNTIME_LIBRARY "${_runtime}")
        endif()
        if(_engine)
            set(_needs_engine TRUE)
        endif()
    endforeach()
    if(_needs_engine)
        if(BML_RUNTIME STREQUAL "virtools")
            list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
            find_package(VirtoolsSDK MODULE REQUIRED)
            if(NOT TARGET CK2)
                add_library(CK2 ALIAS VirtoolsSDK::CK2)
            endif()
            if(NOT TARGET VxMath)
                add_library(VxMath ALIAS VirtoolsSDK::VxMath)
            endif()
        else()
            find_package(SDL3 3.4.8 CONFIG REQUIRED)
            find_package(VxMath CONFIG REQUIRED)
            if(NOT TARGET VxMath AND TARGET VxMath::VxMath)
                add_library(VxMath ALIAS VxMath::VxMath)
            endif()
            find_package(CK2 CONFIG REQUIRED)
        endif()
        set_property(TARGET BML::CK2 PROPERTY INTERFACE_LINK_LIBRARIES CK2)
        set_property(TARGET BML::VxMath PROPERTY INTERFACE_LINK_LIBRARIES VxMath)
        include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/BMLDependencyAbi.cmake")
        bml_dependency_abi(CK2 CKAll.h _ck2)
        bml_dependency_abi(VxMath VxMath.h _vxmath)
        get_target_property(_expected_ck2 BML::BML BML_SDK_CK2_ABI_ID)
        get_target_property(_expected_vxmath BML::BML BML_SDK_VXMATH_ABI_ID)
        if(NOT _ck2 STREQUAL _expected_ck2 OR NOT _vxmath STREQUAL _expected_vxmath)
            message(FATAL_ERROR "BML Engine SDK ABI mismatch: use matching CK2/VxMath headers and public compile settings")
        endif()
    endif()
endfunction()
