include(HoroImGuiDependency)

set(_horo_physics_inspector_sources
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/SceneIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/EditorWidgetContracts.cmake
    physics/ModelTargets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/screens/workspace/panels/inspector/component_fields/PhysicsFieldTargets.cmake
    editor/screens/workspace/panels/inspector/physics/PresentationTargets.cmake)
if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(APPEND _horo_physics_inspector_sources ${_horo_editor_settings_sources})
    list(REMOVE_DUPLICATES _horo_physics_inspector_sources)
endif()

horo_add_isolated_sources(${_horo_physics_inspector_sources})
horo_add_isolated_tests(cmake/HoroPhysicsInspectorFieldTests.cmake)
