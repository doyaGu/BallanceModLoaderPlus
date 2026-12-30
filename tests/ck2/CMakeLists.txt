cmake_minimum_required(VERSION 3.25)
project(BehaviorCK2Regression LANGUAGES CXX)

# Standalone integration tests against the reference CK2 implementation.
set(CK2_SOURCE_DIR "" CACHE PATH "Reference CK2 source directory")
set(CK2_BUILD_DIR "${CK2_SOURCE_DIR}/build" CACHE PATH "Reference CK2 build directory")
set(VXMATH_SOURCE_DIR "${CK2_SOURCE_DIR}/../VxMath" CACHE PATH "Reference VxMath source directory")
if (NOT EXISTS "${CK2_SOURCE_DIR}/include/CKAll.h")
    message(FATAL_ERROR "Set CK2_SOURCE_DIR to the reference CK2 checkout")
endif ()
get_filename_component(BML_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
add_executable(BehaviorCK2Regression
    BehaviorCK2Regression.cpp
    "${BML_ROOT}/src/Behavior/Calls.cpp"
    "${BML_ROOT}/src/Behavior/World.cpp"
    "${BML_ROOT}/src/Behavior/NamedBlocks.cpp"
    "${BML_ROOT}/src/Api/ObjectRefs.cpp"
    "${BML_ROOT}/src/Utils/StringUtils.cpp")
target_compile_features(BehaviorCK2Regression PRIVATE cxx_std_20)
target_include_directories(BehaviorCK2Regression PRIVATE
    "${BML_ROOT}/tests/unit/behavior" "${BML_ROOT}/deps/utf8.h"
    "${BML_ROOT}/src" "${BML_ROOT}/include"
    "${CK2_SOURCE_DIR}/include" "${VXMATH_SOURCE_DIR}/include")
target_compile_definitions(BehaviorCK2Regression PRIVATE
    BML_RUNTIME_SDL=1 BML_EXPORT= NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(BehaviorCK2Regression PRIVATE /utf-8 /EHsc /Zc:strictStrings-)
target_link_libraries(BehaviorCK2Regression PRIVATE
    "${CK2_BUILD_DIR}/lib/$<CONFIG>/CK2.lib"
    "${CK2_BUILD_DIR}/lib/$<CONFIG>/VxMath.lib")

enable_testing()
foreach(CASE IN ITEMS values value-conflict value-overlap slot-set slot-bind slot-value-only
        pin-type pin-type-shared pin-type-foreign)
    add_test(NAME BehaviorCK2-${CASE} COMMAND BehaviorCK2Regression ${CASE})
    set_tests_properties(BehaviorCK2-${CASE} PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${CK2_BUILD_DIR}/bin/$<CONFIG>")
endforeach()
