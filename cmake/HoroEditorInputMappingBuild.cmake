include(HoroImGuiDependency)

set(_horo_input_mapping_sources
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/EditorWidgetContracts.cmake
    editor/core/workspace/DataBusTargets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/localization/Targets.cmake
    editor/ServiceErrorsTargets.cmake
    editor/modals/HostTargets.cmake
    editor/ui/NumberParsingTargets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/screens/workspace/panels/input_mapping/Targets.cmake)
if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(APPEND _horo_input_mapping_sources ${_horo_editor_settings_sources})
    list(REMOVE_DUPLICATES _horo_input_mapping_sources)
endif()

horo_add_isolated_sources(${_horo_input_mapping_sources})
horo_add_isolated_tests(cmake/HoroEditorInputMappingTests.cmake)
