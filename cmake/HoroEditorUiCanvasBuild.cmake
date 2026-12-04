include(HoroImGuiDependency)
include(HoroUtf8procDependency)

set(_horo_canvas_sources
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/AssetCatalogTargets.cmake
    cmake/PlatformFileApiPathTarget.cmake
    cmake/AssetRuntimeTargets.cmake
    cmake/SceneIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/EditorWidgetContracts.cmake
    foundation/time/DurationTargets.cmake
    runtime/ui/CaptionTargets.cmake
    runtime/ui/SceneContractTargets.cmake
    runtime/ui/CoreTargets.cmake
    editor/core/workspace/CommandContractTargets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/ui/PresentationTargets.cmake
    editor/screens/workspace/panels/viewport/CaptionsTargets.cmake
    editor/screens/workspace/ui_canvas/PresentationTargets.cmake)
if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(APPEND _horo_canvas_sources ${_horo_editor_settings_sources})
    list(REMOVE_DUPLICATES _horo_canvas_sources)
endif()

horo_add_isolated_sources(${_horo_canvas_sources})
horo_verify_isolated_links(HoroEditorUiCanvasPresentationInternal
    HoroEditorUiCanvasPresentationModelInternal HoroEditorUiCanvasEditTypes HoroWorkspaceCommandContracts HoroEditorNumberParsingInternal
    HoroRuntimeUiCore HoroSceneIdentity HoroAssetRuntime HoroAssetCatalog HoroAssetRegistrySnapshot HoroAssetIdentity HoroCaptionTransport
    HoroUiSceneContracts HoroUiAccessibilityTypes HoroUiPaintResources HoroEditorGuiContext HoroEditorGuiLiveApi HoroEditorDesignSystem
    HoroEditorLocalization HoroEditorUiLayout HoroEditorIcons HoroEditorTheme HoroEditorControlMetadataInternal
    HoroInputPresentation HoroFoundation HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json utf8proc)
horo_verify_isolated_links(HoroEditorViewportPlayCaptionsInternal
    HoroRuntimeUiCore HoroSceneIdentity HoroAssetRuntime HoroAssetCatalog HoroAssetRegistrySnapshot HoroAssetIdentity HoroCaptionTransport
    HoroUiSceneContracts HoroUiAccessibilityTypes HoroUiPaintResources HoroEditorTheme HoroEditorLocalization
    HoroFoundation HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json utf8proc)
horo_add_isolated_tests(cmake/HoroEditorUiCanvasPresentationTests.cmake)
