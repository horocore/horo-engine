include(HoroImGuiDependency)
include(HoroEditorWidgetsBoundary)

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/SequenceTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/EditorWidgetContracts.cmake
    editor/widgets/Targets.cmake)
horo_configure_editor_widgets_build()
horo_add_isolated_tests(cmake/HoroEditorWidgetsTests.cmake)
