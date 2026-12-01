include(HoroImGuiDependency)

set(_horo_terrain_presentation_sources
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/EditorWidgetContracts.cmake
    runtime/terrain/SourceTargets.cmake
    runtime/terrain/AuthoringTargets.cmake
    editor/core/workspace/DataBusTargets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/localization/Targets.cmake
    editor/ServiceErrorsTargets.cmake
    editor/modals/HostTargets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/screens/workspace/terrain/BrushTargets.cmake
    editor/screens/workspace/terrain/PresentationTargets.cmake)

if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(APPEND _horo_terrain_presentation_sources ${_horo_editor_settings_sources})
    list(REMOVE_DUPLICATES _horo_terrain_presentation_sources)
endif()

horo_add_isolated_sources(${_horo_terrain_presentation_sources})
add_custom_target(HoroEditorTerrainPresentation DEPENDS
    HoroEditorFoliagePalettePresentationInternal HoroEditorTerrainAssetCreationModalInternal)
horo_add_isolated_tests(cmake/HoroTerrainPresentationTests.cmake)
