include(HoroImGuiDependency)

set(_horo_world_composition_sources
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/EditorWidgetContracts.cmake
    runtime/world_streaming/PartitionModelTargets.cmake
    editor/document/WorldDocumentTypesTargets.cmake
    editor/core/workspace/DataBusTargets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/localization/Targets.cmake
    editor/ServiceErrorsTargets.cmake
    editor/modals/HostTargets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/widgets/TableTargets.cmake
    editor/screens/workspace/world/PresentationTargets.cmake
    editor/screens/workspace/panels/world_composition/Targets.cmake)

if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(APPEND _horo_world_composition_sources ${_horo_editor_settings_sources})
    list(REMOVE_DUPLICATES _horo_world_composition_sources)
endif()

horo_add_isolated_sources(${_horo_world_composition_sources})
horo_add_isolated_tests(cmake/HoroWorldCompositionPresentationTests.cmake)
