if(BML_RUNTIME_SDL)
    set(_bml_imgui_file "${BML_SOURCE_DIR}/UI/ImGuiFileSdl.cpp")
    set(_bml_imgui_renderer "${BML_SOURCE_DIR}/UI/imgui_impl_ck2.cpp")
    set(_bml_imgui_deps SDL3::SDL3)
else()
    set(_bml_imgui_renderer "${BML_SOURCE_DIR}/UI/imgui_impl_ck2_win32.cpp")
endif()

add_bml_test(CursorVisibilityPolicyTest
        SOURCES CursorVisibilityPolicyTest.cpp
)

add_bml_test(ImGuiBackendTest
        SOURCES
        ImGuiBackendTest.cpp
        ${_bml_imgui_renderer}
        ${_bml_imgui_file}
        ${IMGUI_SOURCE_DIR}/imgui.cpp
        ${IMGUI_SOURCE_DIR}/imgui_draw.cpp
        ${IMGUI_SOURCE_DIR}/imgui_tables.cpp
        ${IMGUI_SOURCE_DIR}/imgui_widgets.cpp
        DEPENDENCIES ${_bml_imgui_deps}
)
target_include_directories(ImGuiBackendTest BEFORE PRIVATE
        ${IMGUI_SOURCE_DIR}
)
target_compile_definitions(ImGuiBackendTest PRIVATE
        BML_IMGUI_TEST_ENGINE_SOURCE
        BML_TEST_CK2_BACKEND_LOGIC
)

add_bml_test(ColorCodecTest
        SOURCES
        ColorCodecTest.cpp
        ${BML_SOURCE_DIR}/UI/ColorCodec.cpp
)

add_bml_test(ImeStateTest
        SOURCES
        ImeStateTest.cpp
        ${BML_SOURCE_DIR}/UI/Ime/State.cpp
)

if(WIN32)
    target_sources(ImeStateTest PRIVATE ${BML_SOURCE_DIR}/UI/Ime/NativePresentation.cpp)
endif()

add_bml_test(ImePresentationTest
        SOURCES
        ImePresentationTest.cpp
        ${BML_SOURCE_DIR}/UI/Ime/RailLayout.cpp
)

add_bml_test(ImeOwnershipTest
        SOURCES ImeOwnershipTest.cpp
)

add_bml_test(FontRuntimeTest
        SOURCES
        FontRuntimeTest.cpp
        ${BML_SOURCE_DIR}/UI/FontRuntime.cpp
        ${_bml_imgui_file}
        ${IMGUI_SOURCE_DIR}/imgui.cpp
        ${IMGUI_SOURCE_DIR}/imgui_draw.cpp
        ${IMGUI_SOURCE_DIR}/imgui_tables.cpp
        ${IMGUI_SOURCE_DIR}/imgui_widgets.cpp
        DEPENDENCIES
        BMLUtils
        ${_bml_imgui_deps}
)
target_include_directories(FontRuntimeTest BEFORE PRIVATE ${IMGUI_SOURCE_DIR})
target_compile_definitions(FontRuntimeTest PRIVATE
        IMGUI_EXPORT
        BML_TEST_FONT_DIRECTORY="${PROJECT_SOURCE_DIR}/packaging/runtime/ModLoader/Fonts"
)

add_bml_test(BuiMenuTest
        SOURCES
        BuiMenuTest.cpp
        ${BML_SOURCE_DIR}/UI/ImGuiStateRecovery.cpp
        ${_bml_imgui_file}
        ${IMGUI_SOURCE_DIR}/imgui.cpp
        ${IMGUI_SOURCE_DIR}/imgui_draw.cpp
        ${IMGUI_SOURCE_DIR}/imgui_tables.cpp
        ${IMGUI_SOURCE_DIR}/imgui_widgets.cpp
        DEPENDENCIES CK2 VxMath
        ${_bml_imgui_deps}
)
target_include_directories(BuiMenuTest BEFORE PRIVATE
        ${IMGUI_SOURCE_DIR}
)
target_compile_definitions(BuiMenuTest PRIVATE IMGUI_EXPORT)

add_bml_test(AnsiPaletteTest
        SOURCES
        AnsiPaletteTest.cpp
        ${BML_SOURCE_DIR}/UI/AnsiPalette.cpp
        DEPENDENCIES
        BMLUtils
)
# Need ImGui headers for AnsiPalette
target_include_directories(AnsiPaletteTest BEFORE PRIVATE ${IMGUI_SOURCE_DIR})

add_bml_test(GameFontCatalogTest
        SOURCES
        GameFontCatalogTest.cpp
        ${BML_SOURCE_DIR}/UI/GameFontCatalog.cpp
)

add_bml_test(AnsiTextTest
        SOURCES
        AnsiTextTest.cpp
        ${BML_SOURCE_DIR}/UI/AnsiText.cpp
        ${BML_SOURCE_DIR}/UI/AnsiPalette.cpp
        ${_bml_imgui_file}
        ${IMGUI_SOURCE_DIR}/imgui.cpp
        ${IMGUI_SOURCE_DIR}/imgui_draw.cpp
        ${IMGUI_SOURCE_DIR}/imgui_tables.cpp
        ${IMGUI_SOURCE_DIR}/imgui_widgets.cpp
        DEPENDENCIES
        BMLUtils
        ${_bml_imgui_deps}
)
target_include_directories(AnsiTextTest BEFORE PRIVATE ${IMGUI_SOURCE_DIR})
target_compile_definitions(AnsiTextTest PRIVATE IMGUI_EXPORT)

add_bml_test(PaletteCommandTest
        SOURCES
        PaletteCommandTest.cpp
        ${BML_SOURCE_DIR}/UI/PaletteCommand.cpp
        ${BML_SOURCE_DIR}/UI/AnsiText.cpp
        ${BML_SOURCE_DIR}/UI/AnsiPalette.cpp
        ${BML_SOURCE_DIR}/Console/Shell/ShellIo.cpp
        ${_bml_imgui_file}
        ${IMGUI_SOURCE_DIR}/imgui.cpp
        ${IMGUI_SOURCE_DIR}/imgui_draw.cpp
        ${IMGUI_SOURCE_DIR}/imgui_tables.cpp
        ${IMGUI_SOURCE_DIR}/imgui_widgets.cpp
        DEPENDENCIES
        CK2
        VxMath
        BMLUtils
        ${_bml_imgui_deps}
)
target_include_directories(PaletteCommandTest BEFORE PRIVATE ${IMGUI_SOURCE_DIR})
target_compile_definitions(PaletteCommandTest PRIVATE
        IMGUI_EXPORT
        BML_RUNTIME_SDL=${BML_RUNTIME_SDL}
)

add_bml_test(ImGuiStateRecoveryTest
        SOURCES
        ImGuiStateRecoveryTest.cpp
        ${BML_SOURCE_DIR}/UI/ImGuiStateRecovery.cpp
        ${BML_SOURCE_DIR}/UI/ScriptImGui.cpp
        ${_bml_imgui_file}
        ${IMGUI_SOURCE_DIR}/imgui.cpp
        ${IMGUI_SOURCE_DIR}/imgui_draw.cpp
        ${IMGUI_SOURCE_DIR}/imgui_tables.cpp
        ${IMGUI_SOURCE_DIR}/imgui_widgets.cpp
        DEPENDENCIES ${_bml_imgui_deps}
)
target_include_directories(ImGuiStateRecoveryTest BEFORE PRIVATE ${IMGUI_SOURCE_DIR})
target_compile_definitions(ImGuiStateRecoveryTest PRIVATE IMGUI_EXPORT)
