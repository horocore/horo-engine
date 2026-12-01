include(HoroImGuiDependency)

set(_horo_startup_view_sources
    cmake/FoundationJsonTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    editor/localization/Targets.cmake)
if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(APPEND _horo_startup_view_sources ${_horo_editor_settings_sources})
    list(REMOVE_DUPLICATES _horo_startup_view_sources)
endif()

horo_add_isolated_sources(
    ${_horo_startup_view_sources}
    cmake/AssetIdentityTargets.cmake
    cmake/EditorWidgetContracts.cmake
    application/project/VersionTargets.cmake
    editor/project_model/StartupViewModelTargets.cmake
    editor/project_model/CreationControllerTargets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/screens/StartupViewTargets.cmake
    editor/screens/project_creation/ViewTargets.cmake)
horo_verify_isolated_links(HoroEditorStartupViewsInternal
    HoroEditorStartupViewModel HoroEditorGuiContext HoroAssetIdentity HoroProjectVersion HoroFoundation
    HoroEditorLocalization HoroEditorDesignSystem HoroEditorLabelWrapInternal HoroEditorUiLayout HoroEditorTheme
    HoroEditorIcons HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroInputPresentation
    HoroUiAccessibilityTypes HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
horo_verify_isolated_links(HoroEditorProjectCreationController HoroEditorRendererAvailabilityInternal HoroFoundation)
horo_verify_isolated_links(HoroEditorProjectCreationViewInternal
    HoroEditorProjectCreationController HoroEditorRendererAvailabilityInternal
    HoroEditorGuiContext HoroAssetIdentity HoroFoundation HoroInput HoroInputPresentation
    HoroEditorLocalization HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme
    HoroEditorIcons HoroEditorControlMetadataInternal HoroEditorGuiLiveApi
    HoroUiAccessibilityTypes HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
add_custom_target(HoroEditorStartupViews DEPENDS HoroEditorStartupViewsInternal HoroEditorProjectCreationViewInternal)
horo_add_isolated_tests(cmake/HoroEditorStartupViewsTests.cmake)
