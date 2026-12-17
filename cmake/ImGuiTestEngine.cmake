include_guard(GLOBAL)

include(FetchContent)

if (POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif ()

# Dear ImGui Test Engine deliberately tracks Dear ImGui internals. Keep this
# revision close in date to deps/imgui and pin both the commit and archive hash.
FetchContent_Declare(
        imgui_test_engine
        URL https://codeload.github.com/ocornut/imgui_test_engine/tar.gz/d701d63e917b71f6b17f79ef2ae97f6e962a8ae6
        URL_HASH SHA256=9F9E8683FC0F45039E21974B1B1851864CE05C902C8F0336B19697105EDA03E8
)
FetchContent_MakeAvailable(imgui_test_engine)

set(IMGUI_TEST_ENGINE_DIR
        "${imgui_test_engine_SOURCE_DIR}/imgui_test_engine")

set(IMGUI_TEST_ENGINE_SOURCES
        ${IMGUI_TEST_ENGINE_DIR}/imgui_capture_tool.cpp
        ${IMGUI_TEST_ENGINE_DIR}/imgui_te_context.cpp
        ${IMGUI_TEST_ENGINE_DIR}/imgui_te_coroutine.cpp
        ${IMGUI_TEST_ENGINE_DIR}/imgui_te_engine.cpp
        ${IMGUI_TEST_ENGINE_DIR}/imgui_te_exporters.cpp
        ${IMGUI_TEST_ENGINE_DIR}/imgui_te_perftool.cpp
        ${IMGUI_TEST_ENGINE_DIR}/imgui_te_ui.cpp
        ${IMGUI_TEST_ENGINE_DIR}/imgui_te_utils.cpp
)
