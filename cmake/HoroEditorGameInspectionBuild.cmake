include(HoroImGuiDependency)

horo_add_isolated_sources(
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/SceneIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/EditorWidgetContracts.cmake
    runtime/ai/SceneModelTargets.cmake
    runtime/ai/CoreTargets.cmake
    runtime/ai/InspectionTypesTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/screens/workspace/panels/game/Targets.cmake
    editor/screens/workspace/panels/game/InspectionTargets.cmake
    editor/screens/workspace/panels/game/PresentationTargets.cmake)
horo_add_isolated_tests(cmake/HoroGameInspectionTests.cmake)
