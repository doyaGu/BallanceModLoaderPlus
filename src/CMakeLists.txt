set(BML_VERSION_HEADER "${BML_INCLUDE_DIR}/BML/Version.h")
set(BML_VERSION_MAJOR "${PROJECT_VERSION_MAJOR}")
set(BML_VERSION_MINOR "${PROJECT_VERSION_MINOR}")
set(BML_VERSION_PATCH "${PROJECT_VERSION_PATCH}")
set(BML_VERSION "${PROJECT_VERSION}")
configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/Version.h.in"
        "${BML_VERSION_HEADER}"
        @ONLY
)

set(BML_BUILD_VERSION_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(BML_BUILD_VERSION_HEADER "${BML_BUILD_VERSION_DIR}/BuildVersion.h")
set(BML_BUILD_VERSION_HEADER_ARGS
        -DBML_VERSION=${PROJECT_VERSION}
        -DTEMPLATE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/BuildVersion.h.in
        -DOUTPUT_FILE=${BML_BUILD_VERSION_HEADER}
        -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
)

# Generate once during configure so the file exists before CMake validates the
# resource dependencies. The build target refreshes only this private header.
execute_process(
        COMMAND "${CMAKE_COMMAND}"
        ${BML_BUILD_VERSION_HEADER_ARGS}
        -P ${PROJECT_SOURCE_DIR}/cmake/GenerateBuildVersionHeader.cmake
        RESULT_VARIABLE BML_BUILD_VERSION_HEADER_RESULT
)
if (NOT BML_BUILD_VERSION_HEADER_RESULT EQUAL 0)
    message(FATAL_ERROR "Failed to generate ${BML_BUILD_VERSION_HEADER}")
endif ()

add_custom_target(BML_BuildVersionHeader ALL
    COMMAND "${CMAKE_COMMAND}"
        ${BML_BUILD_VERSION_HEADER_ARGS}
        -P ${PROJECT_SOURCE_DIR}/cmake/GenerateBuildVersionHeader.cmake
    BYPRODUCTS "${BML_BUILD_VERSION_HEADER}"
    COMMENT "Generating private build version"
)

# The IMC code generator is an authoring tool for mods that publish their own
# .imc interfaces. The loader ships none of its own, so nothing here runs it;
# the sample interface under tests/codegen/imc is what keeps the generator covered.
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)

add_subdirectory(Utils)

set(BML_PUBLIC_GUID_HEADERS
        ${BML_INCLUDE_DIR}/BML/Guids/3DTransfo.h
        ${BML_INCLUDE_DIR}/BML/Guids/BuildingBlocksAddons1.h
        ${BML_INCLUDE_DIR}/BML/Guids/Cameras.h
        ${BML_INCLUDE_DIR}/BML/Guids/Collisions.h
        ${BML_INCLUDE_DIR}/BML/Guids/Controllers.h
        ${BML_INCLUDE_DIR}/BML/Guids/Grids.h
        ${BML_INCLUDE_DIR}/BML/Guids/Hooks.h
        ${BML_INCLUDE_DIR}/BML/Guids/Interface.h
        ${BML_INCLUDE_DIR}/BML/Guids/Lights.h
        ${BML_INCLUDE_DIR}/BML/Guids/Logics.h
        ${BML_INCLUDE_DIR}/BML/Guids/Materials.h
        ${BML_INCLUDE_DIR}/BML/Guids/MeshModifiers.h
        ${BML_INCLUDE_DIR}/BML/Guids/MidiManager.h
        ${BML_INCLUDE_DIR}/BML/Guids/Narratives.h
        ${BML_INCLUDE_DIR}/BML/Guids/physics_RT.h
        ${BML_INCLUDE_DIR}/BML/Guids/Sounds.h
        ${BML_INCLUDE_DIR}/BML/Guids/TT_DatabaseManager_RT.h
        ${BML_INCLUDE_DIR}/BML/Guids/TT_Gravity_RT.h
        ${BML_INCLUDE_DIR}/BML/Guids/TT_InterfaceManager_RT.h
        ${BML_INCLUDE_DIR}/BML/Guids/TT_ParticleSystems_RT.h
        ${BML_INCLUDE_DIR}/BML/Guids/TT_Toolbox_RT.h
        ${BML_INCLUDE_DIR}/BML/Guids/Visuals.h
        ${BML_INCLUDE_DIR}/BML/Guids/WorldEnvironments.h
)

set(BML_PUBLIC_HEADERS
        ${BML_VERSION_HEADER}
        ${BML_INCLUDE_DIR}/BML/Defines.h
        ${BML_INCLUDE_DIR}/BML/Result.hpp
        ${BML_INCLUDE_DIR}/BML/SemVer.hpp
        ${BML_INCLUDE_DIR}/BML/Types.hpp
        ${BML_INCLUDE_DIR}/BML/Interface.h
        ${BML_INCLUDE_DIR}/BML/Interface.hpp
        ${BML_INCLUDE_DIR}/BML/Mod.h
        ${BML_INCLUDE_DIR}/BML/Context.hpp
        ${BML_INCLUDE_DIR}/BML/Log.hpp
        ${BML_INCLUDE_DIR}/BML/Events.h
        ${BML_INCLUDE_DIR}/BML/Events.hpp
        ${BML_INCLUDE_DIR}/BML/Mods.hpp
        ${BML_INCLUDE_DIR}/BML/Resources.hpp
        ${BML_INCLUDE_DIR}/BML/File.hpp
        ${BML_INCLUDE_DIR}/BML/Mod.hpp
        ${BML_INCLUDE_DIR}/BML/Config.h
        ${BML_INCLUDE_DIR}/BML/Config.hpp
        ${BML_INCLUDE_DIR}/BML/Timer.h
        ${BML_INCLUDE_DIR}/BML/Timer.hpp
        ${BML_INCLUDE_DIR}/BML/Input.h
        ${BML_INCLUDE_DIR}/BML/Input.hpp
        ${BML_INCLUDE_DIR}/BML/Engine.h
        ${BML_INCLUDE_DIR}/BML/Engine.hpp
        ${BML_INCLUDE_DIR}/BML/ImGui.h
        ${BML_INCLUDE_DIR}/BML/ImGui.hpp
        ${BML_INCLUDE_DIR}/BML/Detail/Api.hpp
        ${BML_INCLUDE_DIR}/BML/Detail/Format.hpp
        ${BML_INCLUDE_DIR}/BML/Detail/ModRuntime.hpp
        ${BML_INCLUDE_DIR}/BML/BML.h
        ${BML_INCLUDE_DIR}/BML/Command.h
        ${BML_INCLUDE_DIR}/BML/Command.hpp

        ${BML_INCLUDE_DIR}/BML/DataShare.h
        ${BML_INCLUDE_DIR}/BML/DataShare.hpp
        ${BML_INCLUDE_DIR}/BML/Types.h
        ${BML_INCLUDE_DIR}/BML/Imc.h
        ${BML_INCLUDE_DIR}/BML/ImcWire.hpp
        ${BML_INCLUDE_DIR}/BML/Imc.hpp
        ${BML_INCLUDE_DIR}/BML/TypeConvert.h
        ${BML_INCLUDE_DIR}/BML/Behavior.h
        ${BML_PUBLIC_BEHAVIOR_CPP_HEADERS}
        ${BML_PUBLIC_BEHAVIOR_CPP_DETAIL_HEADERS}
        ${BML_PUBLIC_BEHAVIOR_BLOCK_HEADERS}
        ${BML_INCLUDE_DIR}/BML/Time.h
        ${BML_INCLUDE_DIR}/BML/Time.hpp
        ${BML_INCLUDE_DIR}/BML/Scene.h
        ${BML_INCLUDE_DIR}/BML/Scene.hpp
        ${BML_INCLUDE_DIR}/BML/Gameplay.h
        ${BML_INCLUDE_DIR}/BML/Gameplay.hpp
        ${BML_INCLUDE_DIR}/BML/UI.h
        ${BML_INCLUDE_DIR}/BML/HUD.hpp
        ${BML_INCLUDE_DIR}/BML/ModMenu.h
        ${BML_INCLUDE_DIR}/BML/Menu.hpp
        ${BML_INCLUDE_DIR}/BML/Speedrun.h
        ${BML_INCLUDE_DIR}/BML/Speedrun.hpp

        ${BML_INCLUDE_DIR}/BML/Bui/ImGui.hpp
        ${BML_INCLUDE_DIR}/BML/Bui.hpp
        ${BML_INCLUDE_DIR}/BML/Bui.h

        ${BML_INCLUDE_DIR}/BML/Guids.h
        ${BML_PUBLIC_GUID_HEADERS}

        ${BML_INCLUDE_DIR}/BML/BMLAll.h
)

set(BML_LOADER_PRIVATE_HEADERS
        Loader/LoaderServices.h
        Loader/ModContext.h
        Loader/ModDataPathRegistry.h
        Loader/ModDefinitionValidation.h
        Loader/ModRecord.h
        Loader/ModVersion.h
        Loader/ModCallbacks.h
        Loader/ModCallFrame.h
        Loader/ModLoader.h
        Loader/ModManager.h
        Loader/ModResourceRegistry.h
        Loader/NativeModRegistry.h
)

set(BML_LOADER_SOURCES
        Loader/LoaderServices.cpp
        Loader/ModCallFrame.cpp
        Loader/ModRecord.cpp
        Loader/ModContext.cpp
        Loader/ModDataPathRegistry.cpp
        Loader/ModDefinitionValidation.cpp
        Loader/ModLoader.cpp
        Loader/ModManager.cpp
        Loader/ModResourceRegistry.cpp
        Loader/NativeModRegistry.cpp
        Loader/NativeMod.cpp
        Loader/NativeNotification.cpp
)

set(BML_API_PRIVATE_HEADERS
        Api/Behavior/Codec.h
        Api/BehaviorApi.h
        Api/BuiltinCapabilities.h
        Api/CommandApi.h
        Api/EventApi.h
        Api/EventRegistry.h
        Api/InterfaceRegistry.h
        Api/ObjectRefs.h
)

set(BML_API_SOURCES
        Api/Behavior/Codec.cpp
        Api/Behavior/Edits.cpp
        Api/Behavior/Frames.cpp
        Api/Behavior/Payload.cpp
        Api/Behavior/Table.cpp
        Api/BmlApi.cpp
        Api/BuiApi.cpp
        Api/ModApi.cpp
        Api/ConfigApi.cpp
        Api/TimerApi.cpp
        Api/InputApi.cpp
        Api/InteropApi.cpp
        Api/GameplayRegistrationApi.cpp
        Api/BuiltinCapabilities.cpp
        Api/CommandApi.cpp
        Api/EventApi.cpp
        Api/EventRegistry.cpp
        Api/Errors.cpp
        Api/Interfaces.cpp
        Api/InterfaceRegistry.cpp
        Api/ObjectRefs.cpp
)

if (BML_ENABLE_BEHAVIOR_TEST_INTERFACE)
    list(APPEND BML_API_PRIVATE_HEADERS Api/BehaviorTestApi.h)
    list(APPEND BML_API_SOURCES Api/BehaviorTestApi.cpp)
endif ()

set(BML_DATA_SHARE_PRIVATE_HEADERS
        DataShare/RefCount.h
        DataShare/DataShare.h
)

set(BML_DATA_SHARE_SOURCES
        DataShare/DataShare.cpp
)

set(BML_DIAGNOSTICS_PRIVATE_HEADERS
        Diagnostics/BMLCommand.h
        Diagnostics/SystemReport.h
)

set(BML_DIAGNOSTICS_SOURCES
        Diagnostics/BMLCommand.cpp
        Diagnostics/SystemReport.cpp
)

set(BML_LOGGING_PRIVATE_HEADERS
        Logging/Logger.h
)

set(BML_LOGGING_SOURCES
        Logging/Logger.cpp
)

set(BML_CONFIG_PRIVATE_HEADERS
        Config/BMLConfigMigration.h
        Config/Config.h
        Config/ConfigStore.h
        Config/ConfigValue.h
)

set(BML_CONFIG_SOURCES
        Config/BMLConfigMigration.cpp
        Config/Config.cpp
        Config/ConfigStore.cpp
)

set(BML_CONSOLE_PRIVATE_HEADERS
        Console/CommandRecord.h
        Console/BuiltinCommands.h
        Console/CommandBar.h
        Console/CommandBarTheme.h
        Console/CommandContext.h
        Console/CommandInput.h
        Console/Console.h
        Console/ConsoleLayout.h
        Console/MessageBoard.h
        Console/Shell/FilterCommands.h
        Console/Shell/ShellBuiltins.h
        Console/Shell/ShellCompletion.h
        Console/Shell/ShellDispatcher.h
        Console/Shell/ShellEditing.h
        Console/Shell/ShellEnvironment.h
        Console/Shell/ShellExecutor.h
        Console/Shell/ShellExpander.h
        Console/Shell/ShellHighlighter.h
        Console/Shell/ShellHistory.h
        Console/Shell/ShellIo.h
        Console/Shell/ShellLexer.h
        Console/Shell/ShellParser.h
        Console/Shell/ShellQuoting.h
        Console/Shell/ShellTypes.h
)

set(BML_CONSOLE_SOURCES
        Console/BuiltinCommands.cpp
        Console/CommandBar.cpp
        Console/CommandBarTheme.cpp
        Console/CommandContext.cpp
        Console/CommandInput.cpp
        Console/Console.cpp
        Console/ConsoleLayout.cpp
        Console/MessageBoard.cpp
        Console/Shell/FilterCommands.cpp
        Console/Shell/ShellBuiltins.cpp
        Console/Shell/ShellCompletion.cpp
        Console/Shell/ShellEditing.cpp
        Console/Shell/ShellEnvironment.cpp
        Console/Shell/ShellExecutor.cpp
        Console/Shell/ShellExpander.cpp
        Console/Shell/ShellHighlighter.cpp
        Console/Shell/ShellHistory.cpp
        Console/Shell/ShellIo.cpp
        Console/Shell/ShellLexer.cpp
        Console/Shell/ShellParser.cpp
        Console/Shell/ShellQuoting.cpp
)

set(BML_HUD_PRIVATE_HEADERS
        HUD/FpsCounter.h
        HUD/HUD.h
        HUD/HUDCommand.h
        HUD/HUDRuntime.h
        HUD/RealTimer.h
        HUD/SRTimer.h
)

set(BML_HUD_SOURCES
        HUD/FpsCounter.cpp
        HUD/HUD.cpp
        HUD/HUDAnimation.cpp
        HUD/HUDCommand.cpp
        HUD/HUDRuntime.cpp
        HUD/RealTimer.cpp
        HUD/SRTimer.cpp
)

set(BML_CUSTOM_MAPS_PRIVATE_HEADERS
        CustomMaps/CustomMapLoad.h
        CustomMaps/CustomMaps.h
        CustomMaps/LevelLoader.h
        CustomMaps/MapCatalog.h
        CustomMaps/MapCommand.h
        CustomMaps/MapMenu.h
        CustomMaps/MapMenuState.h
        CustomMaps/MapStaging.h
)

set(BML_CUSTOM_MAPS_SOURCES
        CustomMaps/CustomMaps.cpp
        CustomMaps/LevelLoader.cpp
        CustomMaps/MapCatalog.cpp
        CustomMaps/MapCommand.cpp
        CustomMaps/MapMenu.cpp
        CustomMaps/MapMenuState.cpp
        CustomMaps/MapStaging.cpp
)

set(BML_GAMEPLAY_PRIVATE_HEADERS
        Gameplay/CheatCommand.h
        Gameplay/GameEventHooks.h
        Gameplay/GameplayTweaks.h
        Gameplay/GameplayTypeRegistry.h
)

set(BML_GAMEPLAY_SOURCES
        Gameplay/CheatCommand.cpp
        Gameplay/GameEventHooks.cpp
        Gameplay/GameplayTweaks.cpp
        Gameplay/GameplayTypeRegistry.cpp
)

set(BML_IMC_PRIVATE_HEADERS
        Imc/ImcPrimitives.h
        Imc/ImcRuntime.h
)

set(BML_IMC_SOURCES
        Imc/ImcApi.cpp
        Imc/ImcRuntime.cpp
)

set(BML_MOD_MENU_PRIVATE_HEADERS
        ModMenu/ModMenu.h
        ModMenu/ModsMenuEntry.h
        ModMenu/ModMenuPages.h
        ModMenu/ModMenuModel.h
        ModMenu/ModMenuPresentation.h
        ModMenu/ModMenuSession.h
)

set(BML_MOD_MENU_SOURCES
        ModMenu/ModMenu.cpp
        ModMenu/ModsMenuEntry.cpp
        ModMenu/ModMenuPages.cpp
        ModMenu/ModMenuModel.cpp
        ModMenu/ModMenuPresentation.cpp
        ModMenu/ModMenuSession.cpp
)

set(BML_UI_PRIVATE_HEADERS
        UI/AnsiPalette.h
        UI/AnsiText.h
        UI/BuiInternal.h
        UI/ColorCodec.h
        UI/FontCommand.h
        UI/Ime/Presentation.h
        UI/Ime/PresentationOwnership.h
        UI/Ime/RailLayout.h
        UI/Ime/Runtime.h
        UI/Ime/NativePresentation.h
        UI/Ime/Tsf.h
        UI/Ime/State.h
        UI/FontRuntime.h
        UI/GameFontCatalog.h
        UI/ImGuiStateRecovery.h
        UI/Overlay.h
        UI/OverlayPlatformInput.h
        UI/PaletteCommand.h
        UI/ScriptImGui.h
)

set(BML_UI_SOURCES
        UI/AnsiPalette.cpp
        UI/AnsiText.cpp
        UI/Bui.cpp
        UI/ColorCodec.cpp
        UI/FontCommand.cpp
        UI/Ime/Presentation.cpp
        UI/Ime/RailLayout.cpp
        UI/Ime/State.cpp
        UI/FontRuntime.cpp
        UI/GameFontCatalog.cpp
        UI/ImGuiStateRecovery.cpp
        UI/Overlay.cpp
        UI/PaletteCommand.cpp
        UI/ScriptImGui.cpp
)

set(BML_HOOK_PRIVATE_HEADERS
        Hooks/InputHook.h
        Hooks/BehaviorFunctionPatch.h
        Hooks/HookLifecycle.h
        Hooks/InputCursor.h
        Hooks/RenderHook.h
        Hooks/VTablePatch.h
        Hooks/VTablePatchWin32PageQuery.h
)

set(BML_HOOK_SOURCES
        Hooks/BehaviorFunctionPatch.cpp
        Hooks/HookLifecycle.cpp
        Hooks/ObjectLoadHook.cpp
        Hooks/PhysicsHook.cpp
)

set(BML_BEHAVIOR_PRIVATE_HEADERS
        Behavior/Core/Hash.h
        Behavior/Core/Layout.h
        Behavior/Core/ObjectRef.h
        Behavior/Core/Parameter.h
        Behavior/Core/Status.h
        Behavior/Core/Value.h

        Behavior/Engine/Access.h
        Behavior/Engine/Graph.h
        Behavior/Engine/Message.h
        Behavior/Engine/Pout.h
        Behavior/Engine/Scope.h

        Behavior/Install/Installations.h
        Behavior/Install/Selection.h

        Behavior/Block.h
        Behavior/Callback.h
        Behavior/CKEdit.h
        Behavior/Execution.h
        Behavior/FrameStore.h
        Behavior/Graph.h
        Behavior/Edit/Journal.h
        Behavior/Edit/Ops.h
        Behavior/Edit/Program.h
        Behavior/Edit/Transaction.h
        Behavior/Lifecycle.h
        Behavior/Pattern.h
        Behavior/PrototypeCatalog.h
        Behavior/Relations.h
        Behavior/Runtime.h
        Behavior/Script.h
        Behavior/Sessions.h
        Behavior/Topology.h
        Behavior/Watch.h

        Behavior/Blocks/Hook.h
        Behavior/Blocks/HookBlock.h
        Behavior/Blocks/PhysicsForce.h
        Behavior/Blocks/Text2DView.h
)

set(BML_BEHAVIOR_SOURCES
        Behavior/Core/Layout.cpp
        Behavior/Core/Parameter.cpp
        Behavior/Core/Status.cpp
        Behavior/Core/Value.cpp

        Behavior/Engine/Access.cpp
        Behavior/Engine/Graph.cpp
        Behavior/Engine/Message.cpp
        Behavior/Engine/Pout.cpp

        Behavior/Install/Installations.cpp
        Behavior/Install/Selection.cpp

        Behavior/Block.cpp
        Behavior/Callback.cpp
        Behavior/CKEdit.cpp
        Behavior/CKGraph.cpp
        Behavior/CKPrototypeSource.cpp
        Behavior/Execution.cpp
        Behavior/FrameStore.cpp
        Behavior/Edit/Journal.cpp
        Behavior/Edit/Ops.cpp
        Behavior/Edit/Ops/Interface.cpp
        Behavior/Edit/Ops/Link.cpp
        Behavior/Edit/Ops/Overlay.cpp
        Behavior/Edit/Ops/Structure.cpp
        Behavior/Edit/Ops/Value.cpp
        Behavior/Edit/Program.cpp
        Behavior/Edit/Revert.cpp
        Behavior/Edit/Transaction.cpp
        Behavior/Lifecycle.cpp
        Behavior/Pattern.cpp
        Behavior/PrototypeCatalog.cpp
        Behavior/Relations.cpp
        Behavior/Runtime.cpp
        Behavior/Script.cpp
        Behavior/Sessions.cpp
        Behavior/Topology.cpp
        Behavior/Watch.cpp

        Behavior/Blocks/Hook.cpp
        Behavior/Blocks/HookBlock.cpp
        Behavior/Blocks/PhysicsForce.cpp
        Behavior/Blocks/Text2DView.cpp
)

set(BML_PRIVATE_HEADERS
        ${BML_LOADER_PRIVATE_HEADERS}
        ${BML_API_PRIVATE_HEADERS}
        Engine/DataArray.h
        Engine/Text.h
        ${BML_DATA_SHARE_PRIVATE_HEADERS}
        ${BML_DIAGNOSTICS_PRIVATE_HEADERS}
        ${BML_LOGGING_PRIVATE_HEADERS}
        ${BML_CONFIG_PRIVATE_HEADERS}
        ${BML_CONSOLE_PRIVATE_HEADERS}
        ${BML_HUD_PRIVATE_HEADERS}
        ${BML_CUSTOM_MAPS_PRIVATE_HEADERS}
        ${BML_GAMEPLAY_PRIVATE_HEADERS}
        ${BML_IMC_PRIVATE_HEADERS}
        ${BML_MOD_MENU_PRIVATE_HEADERS}
        ${BML_UI_PRIVATE_HEADERS}
        ${BML_HOOK_PRIVATE_HEADERS}
        ${BML_BEHAVIOR_PRIVATE_HEADERS}
)

set(BML_SOURCES
        ${BML_LOADER_SOURCES}
        ${BML_API_SOURCES}
        Engine/DataArray.cpp
        Engine/Text.cpp
        ${BML_DATA_SHARE_SOURCES}
        ${BML_DIAGNOSTICS_SOURCES}
        ${BML_LOGGING_SOURCES}
        ${BML_CONFIG_SOURCES}
        ${BML_CONSOLE_SOURCES}
        ${BML_HUD_SOURCES}
        ${BML_CUSTOM_MAPS_SOURCES}
        ${BML_GAMEPLAY_SOURCES}
        ${BML_IMC_SOURCES}
        ${BML_MOD_MENU_SOURCES}
        ${BML_UI_SOURCES}
        ${BML_HOOK_SOURCES}
        ${BML_BEHAVIOR_SOURCES}
        BML.rc
)

set_source_files_properties(BML.rc PROPERTIES
        OBJECT_DEPENDS "${BML_BUILD_VERSION_HEADER}"
)

# Keep the script command in both builds so the disabled variant can report why it is unavailable.
set(BML_ANGELSCRIPT_PRIVATE_HEADERS
        AngelScript/ScriptCommand.h
)
set(BML_ANGELSCRIPT_SOURCES
        AngelScript/ScriptCommand.cpp
)
if (BML_WITH_ANGELSCRIPT)
    list(APPEND BML_ANGELSCRIPT_PRIVATE_HEADERS
            AngelScript/CKAngelScriptAdapter.h
            AngelScript/AngelScriptBindings.h
            AngelScript/Bindings/ScriptBindingContext.h
            AngelScript/Bindings/ScriptBindingHelpers.h
            AngelScript/Bindings/ScriptBindingsCore.h
            AngelScript/Bindings/ScriptBindingsConfig.h
            AngelScript/Bindings/ScriptBindingsInput.h
            AngelScript/Bindings/ScriptBindingsEvents.h
            AngelScript/Bindings/ScriptBindingsTimers.h
            AngelScript/Bindings/ScriptBindingsCommands.h
            AngelScript/Bindings/ScriptBindingsDataShare.h
            AngelScript/Bindings/ScriptBindingsImc.h
            AngelScript/Bindings/ScriptBindingsUi.h
            AngelScript/Bindings/ScriptBindingsGameplay.h
            AngelScript/Bindings/ScriptBindingsEngine.h
            AngelScript/AngelScriptImGuiBindings.h
            AngelScript/ScriptApiSurface.h
            AngelScript/ScriptBehavior.h
            AngelScript/ScriptEngineCalls.h
            AngelScript/ScriptBehaviorBindings.inc
            AngelScript/ScriptAngelScriptHandle.h
            AngelScript/ScriptAvailabilityLogLimiter.h
            AngelScript/ScriptCallbackDispatcher.h
            AngelScript/ScriptCallbackEvents.h
            AngelScript/ScriptCommandService.h
            AngelScript/ScriptDataShareService.h
            AngelScript/ScriptDevEvents.h
            AngelScript/ScriptDevToolsService.h
            AngelScript/ScriptDiagnostic.h
            AngelScript/ScriptEventService.h
            AngelScript/ScriptHookBlockService.h
            AngelScript/ScriptImcRecord.h
            AngelScript/ScriptImcService.h
            AngelScript/ScriptLibraryRegistry.h
            AngelScript/ScriptLibraryServices.h
            AngelScript/ScriptLibraryTools.h
            AngelScript/ScriptLibraryValidator.h
            AngelScript/ScriptMenuPageService.h
            AngelScript/ScriptMod.h
            AngelScript/ScriptModContextView.h
            AngelScript/ScriptRuntimeScope.h
            AngelScript/ScriptModDefinition.h
            AngelScript/ScriptModDefinitionBuilder.h
            AngelScript/ScriptModEntryScanner.h
            AngelScript/ScriptModHotReloadPathFilter.h
            AngelScript/ScriptModHotReloadService.h
            AngelScript/ScriptModLifecycle.h
            AngelScript/ScriptModReloadCandidateInternal.h
            AngelScript/ScriptModLoader.h
            AngelScript/ScriptModReloadTransaction.h
            AngelScript/ScriptModRuntime.h
            AngelScript/ScriptModState.h
            AngelScript/ScriptReloadCandidateBuilder.h
            AngelScript/ScriptReloadStateValidator.h
            AngelScript/ScriptReloadStagingCleanup.h
            AngelScript/ScriptSourceSnapshot.h
            AngelScript/ScriptSourceSnapshotBuilder.h
            AngelScript/ScriptStringInterop.h
            AngelScript/ScriptStateBag.h
            AngelScript/ScriptStateMigration.h
            AngelScript/ScriptTimerService.h
            AngelScript/generated/BMLImGuiAngelScriptBindings.h
    )
    if(BML_RUNTIME_SDL)
        list(APPEND BML_ANGELSCRIPT_SOURCES AngelScript/ScriptFileWatcherSdl.cpp)
    else()
        list(APPEND BML_ANGELSCRIPT_SOURCES AngelScript/ScriptFileWatcherWin32.cpp)
    endif()
    list(APPEND BML_ANGELSCRIPT_SOURCES
            AngelScript/AngelScriptBindings.cpp
            AngelScript/Bindings/ScriptBindingContext.cpp
            AngelScript/Bindings/ScriptBindingsCore.cpp
            AngelScript/Bindings/ScriptBindingsConfig.cpp
            AngelScript/Bindings/ScriptBindingsInput.cpp
            AngelScript/Bindings/ScriptBindingsEvents.cpp
            AngelScript/Bindings/ScriptBindingsTimers.cpp
            AngelScript/Bindings/ScriptBindingsCommands.cpp
            AngelScript/Bindings/ScriptBindingsDataShare.cpp
            AngelScript/Bindings/ScriptBindingsImc.cpp
            AngelScript/Bindings/ScriptBindingsUi.cpp
            AngelScript/Bindings/ScriptBindingsGameplay.cpp
            AngelScript/Bindings/ScriptBindingsEngine.cpp
            AngelScript/CKAngelScriptAdapter.cpp
            AngelScript/ScriptApiSurface.cpp
            AngelScript/ScriptBehavior.cpp
            AngelScript/ScriptEngineCalls.cpp
            AngelScript/ScriptCallbackDispatcher.cpp
            AngelScript/ScriptCallbackEvents.cpp
            AngelScript/ScriptCommandService.cpp
            AngelScript/ScriptDataShareService.cpp
            AngelScript/ScriptDevEvents.cpp
            AngelScript/ScriptDevToolsService.cpp
            AngelScript/ScriptDiagnostic.cpp
            AngelScript/ScriptEventService.cpp
            AngelScript/ScriptFunctionSupport.cpp
            AngelScript/ScriptHookBlockService.cpp
            AngelScript/ScriptImcRecord.cpp
            AngelScript/ScriptImcService.cpp
            AngelScript/ScriptLibraryRegistry.cpp
            AngelScript/ScriptLibraryServices.cpp
            AngelScript/ScriptLibraryTools.cpp
            AngelScript/ScriptLibraryValidator.cpp
            AngelScript/ScriptMenuPageService.cpp
            AngelScript/ScriptMod.cpp
            AngelScript/ScriptRuntimeScope.cpp
            AngelScript/ScriptModContextView.cpp
            AngelScript/ScriptModDefinition.cpp
            AngelScript/ScriptModDefinitionBuilder.cpp
            AngelScript/ScriptModEntryScanner.cpp
            AngelScript/ScriptModHotReloadPathFilter.cpp
            AngelScript/ScriptModHotReloadService.cpp
            AngelScript/ScriptModLifecycle.cpp
            AngelScript/ScriptModLoader.cpp
            AngelScript/ScriptModReloadCandidateInternal.cpp
            AngelScript/ScriptModReloadTransaction.cpp
            AngelScript/ScriptModRuntime.cpp
            AngelScript/ScriptModState.cpp
            AngelScript/ScriptReloadCandidateBuilder.cpp
            AngelScript/ScriptReloadStateValidator.cpp
            AngelScript/ScriptReloadStagingCleanup.cpp
            AngelScript/ScriptSourceSnapshotBuilder.cpp
            AngelScript/ScriptStringInterop.cpp
            AngelScript/ScriptStateBag.cpp
            AngelScript/ScriptStateMigration.cpp
            AngelScript/ScriptTimerService.cpp
            AngelScript/AngelScriptImGuiBindings.cpp
            AngelScript/generated/BMLImGuiAngelScriptBindings.cpp
    )

    # The script Behavior projection is a client of the public C++ facade.
    # Reaching into Loader Behavior internals or the facade's Detail headers
    # would let it drift from what native Mods can do.
    set(BML_ANGELSCRIPT_BEHAVIOR_PROJECTION
            AngelScript/ScriptBehavior.h
            AngelScript/ScriptBehavior.cpp
            AngelScript/ScriptBehaviorBindings.inc
            AngelScript/ScriptHookBlockService.h
            AngelScript/ScriptHookBlockService.cpp
    )
    foreach (BML_PROJECTION_FILE IN LISTS BML_ANGELSCRIPT_BEHAVIOR_PROJECTION)
        set(BML_PROJECTION_PATH "${CMAKE_CURRENT_SOURCE_DIR}/${BML_PROJECTION_FILE}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BML_PROJECTION_PATH}")
        file(STRINGS "${BML_PROJECTION_PATH}" BML_PROJECTION_INCLUDES
                REGEX "^[ \t]*#[ \t]*include[ \t]*\"(Behavior/|BML/Behavior/Detail/)")
        if (BML_PROJECTION_INCLUDES)
            message(FATAL_ERROR
                    "${BML_PROJECTION_FILE} includes a Behavior internal or Detail header: "
                    "${BML_PROJECTION_INCLUDES}")
        endif ()
    endforeach ()
else ()
    list(APPEND BML_ANGELSCRIPT_PRIVATE_HEADERS
            AngelScript/AngelScriptBindings.h
    )
    list(APPEND BML_ANGELSCRIPT_SOURCES
            AngelScript/AngelScriptBindingsDisabled.cpp
    )
endif ()

set(IMGUI_HEADERS
        ${IMGUI_SOURCE_DIR}/imgui.h
        ${IMGUI_SOURCE_DIR}/imgui_internal.h
        ${IMGUI_SOURCE_DIR}/imstb_rectpack.h
        ${IMGUI_SOURCE_DIR}/imstb_textedit.h
        ${IMGUI_SOURCE_DIR}/imstb_truetype.h
        ${IMGUI_SOURCE_DIR}/misc/cpp/imgui_stdlib.h
        ${CMAKE_CURRENT_SOURCE_DIR}/UI/imgui_impl_ck2.h
)

set(IMGUI_SOURCES
        ${IMGUI_SOURCE_DIR}/imgui.cpp
        ${IMGUI_SOURCE_DIR}/imgui_draw.cpp
        ${IMGUI_SOURCE_DIR}/imgui_widgets.cpp
        ${IMGUI_SOURCE_DIR}/imgui_demo.cpp
        ${IMGUI_SOURCE_DIR}/imgui_tables.cpp
        ${IMGUI_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/UI/imgui_impl_ck2.cpp
)

if(BML_RUNTIME_SDL)
    list(APPEND BML_SOURCES BML.cpp
        Hooks/InputHookSdl.cpp Hooks/InputVTable.h Hooks/InputVTableMsvc.h Hooks/VTablePatchSdl.cpp
        Hooks/RenderHook.cpp UI/OverlayPlatformInputSdl.cpp UI/ImGuiFileSdl.cpp)
    list(APPEND IMGUI_SOURCES ${IMGUI_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp)
else()
    list(APPEND BML_SOURCES BMLWin32.cpp
        Hooks/InputHookWin32.cpp Hooks/VTablePatchWin32.cpp Hooks/RenderHookWin32.cpp
        UI/OverlayPlatformInputWin32.cpp Diagnostics/SystemReportWin32.cpp)
    list(REMOVE_ITEM IMGUI_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/UI/imgui_impl_ck2.cpp)
    list(APPEND IMGUI_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/UI/imgui_impl_ck2_win32.cpp)
    list(REMOVE_ITEM BML_SOURCES Diagnostics/SystemReport.cpp)
    list(APPEND IMGUI_SOURCES ${IMGUI_SOURCE_DIR}/backends/imgui_impl_win32.cpp)
endif()

if(WIN32)
    list(APPEND BML_SOURCES UI/Ime/NativePresentation.cpp UI/Ime/Tsf.cpp)
    if(BML_RUNTIME_SDL)
        list(APPEND BML_SOURCES UI/Ime/Runtime.cpp)
    else()
        list(APPEND BML_SOURCES UI/Ime/RuntimeWin32.cpp)
    endif()
else()
    list(REMOVE_ITEM BML_SOURCES BML.rc)
    list(APPEND BML_SOURCES UI/Ime/RuntimeSdl.cpp)
endif()

add_library(BML_Objects OBJECT
        Platform/ModAbi.cpp
        ${BML_SOURCES} ${BML_PUBLIC_HEADERS} ${BML_PRIVATE_HEADERS}
        ${BML_ANGELSCRIPT_PRIVATE_HEADERS}
        ${BML_ANGELSCRIPT_SOURCES}
        ${IMGUI_SOURCES} ${IMGUI_HEADERS}
        ${BML_BUILD_VERSION_HEADER}
)

# Only the declared C API, CK plugin entry and optional ImGui ABI are exported.
# Private lifecycle/service vtables are implementation details of this module.
set_target_properties(BML_Objects PROPERTIES
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN TRUE
    POSITION_INDEPENDENT_CODE ON
)

target_compile_features(BML_Objects PUBLIC cxx_std_20)
target_compile_options(BML_Objects PRIVATE
        $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/MP>
)
target_include_directories(BML_Objects
        PUBLIC
        $<BUILD_INTERFACE:${BML_INCLUDE_DIR}>
        $<BUILD_INTERFACE:${BML_ABI_INCLUDE_DIR}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${IMGUI_SOURCE_DIR}
        ${BML_BUILD_VERSION_DIR}
)
if (BML_WITH_ANGELSCRIPT)
    target_include_directories(BML_Objects PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/AngelScript
            ${CKANGELSCRIPT_INCLUDE_DIR}
            ${CKANGELSCRIPT_ANGELSCRIPT_INCLUDE_DIR}
    )
endif ()
target_link_libraries(BML_Objects
        PRIVATE
        BML::CK2 BML::VxMath
        BMLUtils
        onig
)
if(BML_RUNTIME_SDL)
    target_link_libraries(BML_Objects PRIVATE SDL3::SDL3)
else()
    target_link_libraries(BML_Objects PRIVATE minhook)
endif()
if(WIN32)
    target_link_libraries(BML_Objects PRIVATE imm32 comctl32 ole32 oleaut32 uuid)
endif()
add_dependencies(BML_Objects BML_BuildVersionHeader)
if(BML_WITH_ANGELSCRIPT AND BML_BUILD_SCRIPT_RUNTIME AND TARGET CKAngelScript)
    add_dependencies(BML_Objects CKAngelScript)
endif()
target_compile_definitions(BML_Objects
        PUBLIC
        BML_RUNTIME_SDL=${BML_RUNTIME_SDL}
        PRIVATE
        IMGUI_USER_CONFIG="BMLImGuiConfig.h"
        BML_BUILD_CONFIGURATION="$<CONFIG>"
        BML_EXPORTS IMGUI_EXPORT
        _WIN32_WINNT=0x0A00 WINVER=0x0A00
        BML_ENABLE_ANGELSCRIPT=$<BOOL:${BML_WITH_ANGELSCRIPT}>
        BML_ENABLE_BEHAVIOR_TEST_INTERFACE=$<BOOL:${BML_ENABLE_BEHAVIOR_TEST_INTERFACE}>
        BML_ENABLE_UI_AUTOMATION=$<BOOL:${BML_BUILD_UI_AUTOMATION}>
)

add_library(BML SHARED
        $<TARGET_OBJECTS:BML_Objects>
)

# Only the declared C API, CK plugin entry and optional ImGui ABI are exported.
# Private lifecycle/service vtables are implementation details of this module.
set_target_properties(BML PROPERTIES
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN TRUE
)

if (BML_BUILD_UI_AUTOMATION)
    include("${PROJECT_SOURCE_DIR}/tests/ui/PlayerSources.cmake")
endif ()

target_compile_features(BML PUBLIC cxx_std_20)
# Header-only wrapper state must remain local even for consumers that create a
# target directly instead of using bml_add_mod.
target_compile_options(BML INTERFACE
    "$<$<COMPILE_LANG_AND_ID:CXX,AppleClang,Clang,GNU>:-fvisibility=hidden>"
    "$<$<COMPILE_LANG_AND_ID:CXX,AppleClang,Clang,GNU>:-fvisibility-inlines-hidden>"
    "$<$<COMPILE_LANG_AND_ID:C,MSVC>:/utf-8>"
    "$<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/utf-8>")

target_compile_options(BML PRIVATE
        $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/MP>
)

target_include_directories(BML
        PUBLIC
        $<BUILD_INTERFACE:${BML_INCLUDE_DIR}>
        $<BUILD_INTERFACE:${BML_ABI_INCLUDE_DIR}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${IMGUI_SOURCE_DIR}
        ${BML_BUILD_VERSION_DIR}
)

if (BML_WITH_ANGELSCRIPT)
    target_include_directories(BML PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/AngelScript
            ${CKANGELSCRIPT_INCLUDE_DIR}
            ${CKANGELSCRIPT_ANGELSCRIPT_INCLUDE_DIR}
    )
endif ()

target_link_libraries(BML
        PRIVATE
        BML::CK2 BML::VxMath
        BMLUtils
        onig
)

if(BML_RUNTIME_SDL)
    target_link_libraries(BML PRIVATE SDL3::SDL3)
else()
    target_link_libraries(BML PRIVATE minhook)
endif()
if(WIN32)
    target_link_libraries(BML PRIVATE imm32 comctl32 ole32 oleaut32 uuid)
endif()
if(APPLE)
    set_target_properties(BML PROPERTIES INSTALL_RPATH "@loader_path;@loader_path/../Bin")
elseif(UNIX)
    set_target_properties(BML PROPERTIES INSTALL_RPATH "$ORIGIN;$ORIGIN/../Bin")
endif()

add_dependencies(BML BML_BuildVersionHeader)
if(BML_WITH_ANGELSCRIPT AND BML_BUILD_SCRIPT_RUNTIME AND TARGET CKAngelScript)
    add_dependencies(BML CKAngelScript)
endif()

target_compile_definitions(BML
        PUBLIC
        BML_RUNTIME_SDL=${BML_RUNTIME_SDL}
        PRIVATE
        IMGUI_USER_CONFIG="BMLImGuiConfig.h"
        BML_BUILD_CONFIGURATION="$<CONFIG>"
        BML_EXPORTS IMGUI_EXPORT
        _WIN32_WINNT=0x0A00 WINVER=0x0A00
        BML_ENABLE_ANGELSCRIPT=$<BOOL:${BML_WITH_ANGELSCRIPT}>
        BML_ENABLE_BEHAVIOR_TEST_INTERFACE=$<BOOL:${BML_ENABLE_BEHAVIOR_TEST_INTERFACE}>
        BML_ENABLE_UI_AUTOMATION=$<BOOL:${BML_BUILD_UI_AUTOMATION}>
)

set_target_properties(BML PROPERTIES
        OUTPUT_NAME "BMLPlus"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)

install(FILES "${BML_ABI_INCLUDE_DIR}/BML/Abi.h" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/BML")
install(FILES "${PROJECT_BINARY_DIR}/abi/$<CONFIG>/BML.abi.json" DESTINATION "${CMAKE_INSTALL_DATADIR}/BML")

add_library(BMLEngine INTERFACE)
add_library(BML::Engine ALIAS BMLEngine)
set_target_properties(BMLEngine PROPERTIES EXPORT_NAME Engine
    INTERFACE_BML_ENGINE_ABI "${BML_ENGINE_ABI_ID}")
set_property(TARGET BMLEngine APPEND PROPERTY COMPATIBLE_INTERFACE_STRING BML_ENGINE_ABI)
target_link_libraries(BMLEngine INTERFACE BML BML::CK2 BML::VxMath)
add_library(BMLBehavior INTERFACE)
add_library(BML::Behavior ALIAS BMLBehavior)
set_target_properties(BMLBehavior PROPERTIES EXPORT_NAME Behavior)
target_link_libraries(BMLBehavior INTERFACE BMLEngine)
add_library(BMLImGui INTERFACE)
add_library(BML::ImGui ALIAS BMLImGui)
set_target_properties(BMLImGui PROPERTIES EXPORT_NAME ImGui
    INTERFACE_BML_IMGUI_ABI "${BML_IMGUI_ABI_ID}")
set_property(TARGET BMLImGui APPEND PROPERTY COMPATIBLE_INTERFACE_STRING BML_IMGUI_ABI)
target_link_libraries(BMLImGui INTERFACE BML)
target_include_directories(BMLImGui INTERFACE
    $<BUILD_INTERFACE:${IMGUI_SOURCE_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_definitions(BMLImGui INTERFACE
    "$<BUILD_INTERFACE:IMGUI_USER_CONFIG=\"${CMAKE_CURRENT_SOURCE_DIR}/BMLImGuiConfig.h\">"
    "$<INSTALL_INTERFACE:IMGUI_USER_CONFIG=\"BMLImGuiConfig.h\">")
install(TARGETS BMLEngine BMLBehavior BMLImGui EXPORT BMLTargets)

install(TARGETS BML
        EXPORT BMLTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

foreach (BML_PUBLIC_HEADER IN LISTS BML_PUBLIC_HEADERS)
    file(RELATIVE_PATH BML_PUBLIC_HEADER_RELATIVE "${BML_INCLUDE_DIR}" "${BML_PUBLIC_HEADER}")
    get_filename_component(BML_PUBLIC_HEADER_DIRECTORY "${BML_PUBLIC_HEADER_RELATIVE}" DIRECTORY)
    install(FILES "${BML_PUBLIC_HEADER}"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${BML_PUBLIC_HEADER_DIRECTORY}"
    )
endforeach ()

install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/imconfig.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/BMLImGuiConfig.h"
        "${IMGUI_SOURCE_DIR}/imgui.h"
        "${IMGUI_SOURCE_DIR}/imgui_internal.h"
        "${IMGUI_SOURCE_DIR}/imstb_rectpack.h"
        "${IMGUI_SOURCE_DIR}/imstb_textedit.h"
        "${IMGUI_SOURCE_DIR}/imstb_truetype.h"
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

install(EXPORT BMLTargets
        NAMESPACE BML::
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/BML"
)

configure_package_config_file(
        "${PROJECT_SOURCE_DIR}/cmake/BMLConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/BMLConfig.cmake"
        INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/BML"
)

write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/BMLConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMinorVersion
)

install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/BMLConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/BMLConfigVersion.cmake"
        "${PROJECT_SOURCE_DIR}/cmake/BMLMod.cmake"
        "${PROJECT_SOURCE_DIR}/cmake/BMLDependencyAbi.cmake"
        "${PROJECT_SOURCE_DIR}/cmake/BMLInterface.cmake"
        "${PROJECT_SOURCE_DIR}/cmake/BMLInterfacePackageConfig.cmake.in"
        "${PROJECT_SOURCE_DIR}/cmake/BMLImc.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/BML"
)
if(NOT BML_RUNTIME_SDL)
    install(FILES "${PROJECT_SOURCE_DIR}/cmake/FindVirtoolsSDK.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/BML")
endif()
if(BML_RUNTIME STREQUAL "sdl" AND APPLE)
    install(FILES "${PROJECT_SOURCE_DIR}/cmake/FinalizeSdlMod.cmake"
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/BML")
endif()

install(FILES
        "${PROJECT_SOURCE_DIR}/tools/imc_codegen.py"
        "${PROJECT_SOURCE_DIR}/tools/interface_codegen.py"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/BML/tools"
)

install(FILES
        "${PROJECT_SOURCE_DIR}/packaging/sdk/README.md"
        "${PROJECT_SOURCE_DIR}/packaging/sdk/README_zh-CN.md"
        DESTINATION "."
)
install(FILES "${PROJECT_SOURCE_DIR}/deps/p256-m/apache-2.0.txt"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/BML/licenses" RENAME p256-m.txt)
install(FILES "${PROJECT_SOURCE_DIR}/deps/rhash-sha256/COPYING"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/BML/licenses" RENAME rhash-sha256.txt)
install(FILES "${PROJECT_SOURCE_DIR}/deps/CRYPTO-NOTICES.txt"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/BML/licenses")

install(FILES
        "${PROJECT_SOURCE_DIR}/templates/README.md"
        DESTINATION "templates"
)

install(DIRECTORY
        "${PROJECT_SOURCE_DIR}/templates/native-mod-template"
        "${PROJECT_SOURCE_DIR}/templates/native-interface-provider-template"
        "${PROJECT_SOURCE_DIR}/templates/native-interface-consumer-template"
        "${PROJECT_SOURCE_DIR}/templates/native-imc-provider-template"
        DESTINATION "templates"
)

install(DIRECTORY
        "${PROJECT_SOURCE_DIR}/examples/native-c-mod"
        "${PROJECT_SOURCE_DIR}/examples/native-mod"
        "${PROJECT_SOURCE_DIR}/examples/native-interface-provider"
        "${PROJECT_SOURCE_DIR}/examples/native-interface-consumer"
        DESTINATION "examples"
)

install(FILES
        "${PROJECT_SOURCE_DIR}/scripts/bml.cmd"
        "${PROJECT_SOURCE_DIR}/scripts/bml.py"
        "${PROJECT_SOURCE_DIR}/scripts/bml_installer.py"
        "${PROJECT_SOURCE_DIR}/scripts/install-bml.cmd"
        DESTINATION "scripts"
)
install(PROGRAMS
        "${PROJECT_SOURCE_DIR}/scripts/bml"
        "${PROJECT_SOURCE_DIR}/scripts/install-bml"
        DESTINATION "scripts"
)


install(FILES
        "${PROJECT_SOURCE_DIR}/docs/en/modding.md"
        "${PROJECT_SOURCE_DIR}/docs/en/native-mod-api.md"
        "${PROJECT_SOURCE_DIR}/docs/en/native-mod-migration.md"
        "${PROJECT_SOURCE_DIR}/docs/en/native-api-routes.md"
        "${PROJECT_SOURCE_DIR}/docs/en/behavior-authoring.md"
        "${PROJECT_SOURCE_DIR}/docs/en/imc-author-guide.md"
        "${PROJECT_SOURCE_DIR}/docs/en/imc.md"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/BML/docs/en"
)

install(FILES
        "${PROJECT_SOURCE_DIR}/docs/zh-CN/modding.md"
        "${PROJECT_SOURCE_DIR}/docs/zh-CN/native-mod-api.md"
        "${PROJECT_SOURCE_DIR}/docs/zh-CN/native-mod-migration.md"
        "${PROJECT_SOURCE_DIR}/docs/zh-CN/native-api-routes.md"
        "${PROJECT_SOURCE_DIR}/docs/zh-CN/behavior-authoring.md"
        "${PROJECT_SOURCE_DIR}/docs/zh-CN/imc-author-guide.md"
        "${PROJECT_SOURCE_DIR}/docs/zh-CN/imc.md"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/BML/docs/zh-CN"
)

if (BML_WITH_ANGELSCRIPT)
    install(FILES
            "${PROJECT_SOURCE_DIR}/docs/api/as.predefined"
            "${PROJECT_SOURCE_DIR}/docs/api/bml-script-mod-api.as"
            "${PROJECT_SOURCE_DIR}/docs/api/bml-imgui-api.as"
            DESTINATION "docs/api"
    )

    install(DIRECTORY
            "${PROJECT_SOURCE_DIR}/docs/en/script-mod"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/BML/docs/en"
            FILES_MATCHING PATTERN "*.md"
    )

    install(FILES
            "${PROJECT_SOURCE_DIR}/docs/zh-CN/api.md"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/BML/docs/zh-CN"
    )

    install(DIRECTORY
            "${PROJECT_SOURCE_DIR}/docs/zh-CN/script-mod-tutorial"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/BML/docs/zh-CN"
            FILES_MATCHING PATTERN "*.md"
    )

    install(DIRECTORY
            "${PROJECT_SOURCE_DIR}/examples/script-mod"
            DESTINATION "examples"
            FILES_MATCHING PATTERN "*.md" PATTERN "*.as"
    )

    install(DIRECTORY
            "${PROJECT_SOURCE_DIR}/templates/script-mod-template"
            DESTINATION "templates"
    )

endif ()
