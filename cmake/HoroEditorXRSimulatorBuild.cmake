include(HoroImGuiDependency)

set(xr_simulator_sources
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/RenderSurfaceTargets.cmake
    cmake/XRRuntimeTargets.cmake
    cmake/EditorWidgetContracts.cmake
    runtime/xr/input/Targets.cmake
    runtime/xr/simulator/Targets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/gameplay/host/PlayStateTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/xr/ModelTargets.cmake
    editor/xr/ControlsViewTargets.cmake
    editor/xr/PanelViewTargets.cmake)
if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(APPEND xr_simulator_sources ${_horo_editor_settings_sources})
    list(REMOVE_DUPLICATES xr_simulator_sources)
endif()

horo_add_isolated_sources(${xr_simulator_sources})
horo_verify_isolated_links(HoroEditorXRSimulatorControlsViewInternal
    HoroXRSimulator HoroXRRuntime HoroXRRuntimeHostInterface HoroXRInputBindings HoroXRCoreApi HoroXRViewPlan
    HoroRenderSurface HoroRenderResourceIdentity HoroInput HoroInputPresentation
    HoroFoundation HoroEditorLocalization HoroThirdPartyImGui nlohmann_json)
horo_verify_isolated_links(HoroEditorXRSimulatorPanelViewInternal
    HoroEditorPlayStateInternal HoroEditorXRSimulatorModel HoroEditorLocalization HoroEditorGuiContext
    HoroEditorXRSimulatorControlsViewInternal HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons
    HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroUiAccessibilityTypes HoroFoundationJsonInternal
    HoroXRSimulator HoroXRRuntime HoroXRRuntimeHostInterface HoroXRInputBindings HoroXRCoreApi HoroXRViewPlan
    HoroRenderSurface HoroRenderResourceIdentity HoroInput HoroInputPresentation HoroFoundation HoroThirdPartyImGui nlohmann_json)
horo_add_isolated_tests(cmake/HoroXRSimulatorTests.cmake)
