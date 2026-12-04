if (BML_WITH_ANGELSCRIPT)
    add_bml_test(ScriptModHotReloadPathFilterTest
            SOURCES
            ScriptModHotReloadPathFilterTest.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptModHotReloadPathFilter.cpp
            DEPENDENCIES BML_PathUtils
            CK2 VxMath
    )

    add_bml_test(ScriptServiceLifecycleTest
            SOURCES
            ScriptServiceLifecycleTest.cpp
            ScriptCommandRegistrationTest.cpp
            ScriptServiceLifecycleStubs.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptCommandService.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptCallbackEvents.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptDataShareService.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptDiagnostic.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptFunctionSupport.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptStringInterop.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptTimerService.cpp
            ${BML_SOURCE_DIR}/Console/Shell/ShellIo.cpp
            ${BML_SOURCE_DIR}/DataShare/DataShare.cpp
            ${BML_SOURCE_DIR}/Loader/ModCallFrame.cpp
            ${BML_SOURCE_DIR}/Loader/ModResourceRegistry.cpp
            DEPENDENCIES
            BML_StringUtils
            CK2 VxMath
    )
    target_compile_options(ScriptServiceLifecycleTest PRIVATE
            $<$<CXX_COMPILER_ID:MSVC>:/Gy>
    )
    target_link_options(ScriptServiceLifecycleTest PRIVATE
            $<$<CXX_COMPILER_ID:MSVC>:/OPT:REF>
    )

    add_bml_test(ScriptModStateTest
            SOURCES
            ScriptModStateTest.cpp
            ${BML_SOURCE_DIR}/AngelScript/CKAngelScriptAdapter.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptDiagnostic.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptModState.cpp
            DEPENDENCIES CK2 VxMath
    )

    add_bml_test(ScriptModRuntimeTest
            SOURCES
            ScriptModRuntimeTest.cpp
            ScriptModRuntimeTestStubs.cpp
            ${BML_SOURCE_DIR}/AngelScript/CKAngelScriptAdapter.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptDiagnostic.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptModLifecycle.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptModRuntime.cpp
            DEPENDENCIES CK2 VxMath
    )
    target_compile_definitions(ScriptModRuntimeTest PRIVATE BML_SCRIPT_RUNTIME_TEST_ACCESS)

    add_bml_test(ScriptLibraryRegistryTest
            SOURCES
            ScriptLibraryRegistryTest.cpp
            ${BML_SOURCE_DIR}/AngelScript/CKAngelScriptAdapter.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptDiagnostic.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptLibraryRegistry.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptLibraryTools.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptLibraryValidator.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptModEntryScanner.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptSourceSnapshotBuilder.cpp
            DEPENDENCIES
            BML_PathUtils
            BML_StringUtils
            BML_CryptoUtils
            CK2 VxMath
    )

    add_bml_test(ScriptSourceSnapshotBuilderTest
            SOURCES
            ScriptSourceSnapshotBuilderTest.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptLibraryRegistry.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptSourceSnapshotBuilder.cpp
            ${BML_SOURCE_DIR}/AngelScript/CKAngelScriptAdapter.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptDiagnostic.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptModEntryScanner.cpp
            DEPENDENCIES
            BML_PathUtils
            BML_StringUtils
            BML_CryptoUtils
            CK2 VxMath
    )

    add_bml_test(ScriptStateBagTest
            SOURCES
            ScriptStateBagTest.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptStateBag.cpp
    )

    add_bml_test(ScriptReloadStagingCleanupTest
            SOURCES
            ScriptReloadStagingCleanupTest.cpp
            ${PROJECT_SOURCE_DIR}/tests/support/Logger.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptReloadStagingCleanup.cpp
            DEPENDENCIES
            BML_PathUtils
            BML_StringUtils
    )

    add_bml_test(ScriptEventServiceTest
            SOURCES
            ScriptEventServiceTest.cpp
            ScriptServiceLifecycleStubs.cpp
            ${BML_SOURCE_DIR}/Api/EventRegistry.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptEventService.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptCallbackEvents.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptDiagnostic.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptFunctionSupport.cpp
            ${BML_SOURCE_DIR}/AngelScript/ScriptStringInterop.cpp
            ${BML_SOURCE_DIR}/Loader/ModCallFrame.cpp
            ${BML_SOURCE_DIR}/Loader/ModResourceRegistry.cpp
            DEPENDENCIES
            BML_StringUtils
            CK2 VxMath
    )

    foreach(_script_object_test IN ITEMS ScriptReloadTransactionTest ScriptExtensionLifecycleTest)
        add_executable(${_script_object_test}
                ${_script_object_test}.cpp
                $<TARGET_OBJECTS:BML_Objects>
        )
        target_include_directories(${_script_object_test} PRIVATE
                "${BML_INCLUDE_DIR}"
                "${BML_ABI_INCLUDE_DIR}"
                "${BML_SOURCE_DIR}"
                "${BML_SOURCE_DIR}/Utils"
                "${BML_SOURCE_DIR}/AngelScript"
                "${IMGUI_SOURCE_DIR}"
                "${CKANGELSCRIPT_INCLUDE_DIR}"
                "${CKANGELSCRIPT_ANGELSCRIPT_INCLUDE_DIR}"
        )
        if(BML_BUILD_UI_AUTOMATION)
            target_include_directories(${_script_object_test} PRIVATE
                    "${PROJECT_SOURCE_DIR}/tests/ui"
                    ${imgui_test_engine_SOURCE_DIR}
                    ${IMGUI_TEST_ENGINE_DIR}
            )
        endif()
        target_link_libraries(${_script_object_test} PRIVATE
                gtest_main
                gmock
                BML::CK2 BML::VxMath
                BMLUtils
                onig
                $<$<BOOL:${BML_RUNTIME_SDL}>:SDL3::SDL3>
        )
        if(WIN32)
            target_link_libraries(${_script_object_test} PRIVATE imm32 comctl32 ole32 oleaut32 uuid)
        endif()
        if(NOT BML_RUNTIME_SDL)
            target_link_libraries(${_script_object_test} PRIVATE minhook)
        endif()
        target_compile_definitions(${_script_object_test} PRIVATE
                "BML_EXPORTS"
                "IMGUI_EXPORT"
                "BML_TEST"
                "BML_RUNTIME_SDL=${BML_RUNTIME_SDL}"
                "IMGUI_USER_CONFIG=\"BMLImGuiConfig.h\""
                "BML_ENABLE_ANGELSCRIPT=$<BOOL:${BML_WITH_ANGELSCRIPT}>"
                "BML_ENABLE_UI_AUTOMATION=$<BOOL:${BML_BUILD_UI_AUTOMATION}>"
        )
        set_target_properties(${_script_object_test} PROPERTIES FOLDER "Tests")
        add_test(NAME ${_script_object_test} COMMAND $<TARGET_FILE:${_script_object_test}>)
    endforeach()

    target_include_directories(ScriptExtensionLifecycleTest PRIVATE
            "${PROJECT_SOURCE_DIR}/tests/player/sdl"
    )
    target_compile_definitions(ScriptExtensionLifecycleTest PRIVATE
            "BML_TEST_REPO_ROOT=\"${PROJECT_SOURCE_DIR}\""
    )
    if(TARGET CKAngelScript)
        foreach(_script_object_test IN ITEMS ScriptReloadTransactionTest ScriptExtensionLifecycleTest)
            add_dependencies(${_script_object_test} CKAngelScript)
            target_compile_definitions(${_script_object_test} PRIVATE
                    "BML_TEST_ANGELSCRIPT_PLUGIN_PATH=\"$<TARGET_FILE:CKAngelScript>\""
            )
        endforeach()
    else()
        foreach(_script_object_test IN ITEMS ScriptReloadTransactionTest ScriptExtensionLifecycleTest)
            target_compile_definitions(${_script_object_test} PRIVATE
                    "BML_TEST_ANGELSCRIPT_PLUGIN_PATH=\"${CKANGELSCRIPT_RUNTIME_DLL}\""
            )
        endforeach()
    endif()
endif ()

add_bml_test(ScriptDevEventsTest
        SOURCES
        ScriptDevEventsTest.cpp
        ${BML_SOURCE_DIR}/AngelScript/ScriptDevEvents.cpp
        DEPENDENCIES
        BML_StringUtils
)
