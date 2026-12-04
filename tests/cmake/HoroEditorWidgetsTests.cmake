include(cmake/HoroEditorUiLayoutTests.cmake)

add_executable(HoroEditorUiTableTests unit/editor/EditorUiTableTests.cpp)
target_include_directories(HoroEditorUiTableTests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(HoroEditorUiTableTests PRIVATE HoroEngine::EditorUiTable)
add_dependencies(HoroEditorUiTableTests HoroEditorUiTablePublicHeaderConsumer)
horo_register_catch_test(HoroEditorUiTableTests LINUX_FOCUSED LINUX_ISOLATED_PROFILE editor-widgets
    LABELS "native;headless;editor")

add_executable(HoroEditorWidgetTests unit/editor/ActivityButtonIdentityTests.cpp)
target_link_libraries(HoroEditorWidgetTests PRIVATE HoroEngine::EditorDesignSystem)

add_executable(HoroEditorSnackbarTests unit/editor/EditorSnackbarHostTests.cpp)
target_link_libraries(HoroEditorSnackbarTests PRIVATE HoroEngine::EditorSnackbar)
add_dependencies(HoroEditorSnackbarTests HoroEditorSnackbarPublicHeaderConsumer)
horo_register_catch_test(HoroEditorSnackbarTests LINUX_FOCUSED LINUX_ISOLATED_PROFILE editor-widgets
    LABELS "editor;headless;sonar-coverage")

add_executable(HoroEditorSequenceTimelineTests unit/editor/SequenceTimelineRenderTests.cpp)
target_link_libraries(HoroEditorSequenceTimelineTests PRIVATE HoroEngine::EditorSequenceTimeline)
add_dependencies(HoroEditorSequenceTimelineTests
    HoroCinematicSequenceAssetPublicHeaderConsumer HoroEditorSequenceTimelineModelPublicHeaderConsumer
    HoroEditorSequenceTimelinePublicHeaderConsumer)

add_executable(HoroEditorSequenceDocumentViewTests unit/editor/SequenceDocumentViewTests.cpp)
target_include_directories(HoroEditorSequenceDocumentViewTests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(HoroEditorSequenceDocumentViewTests PRIVATE HoroEditorSequenceDocumentViewInternal
    HoroEngine::EditorTheme HoroEngine::EditorLocalization)

add_executable(HoroEditorUiComponentsRenderTests
        unit/editor/EditorUiComponentsRenderTests.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroEditorUiComponentsRenderTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorUiComponentsRenderTests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(HoroEditorUiComponentsRenderTests
    PRIVATE HoroEngine::EditorDesignSystem HoroEditorControlMetadataInternal)

horo_register_catch_test(HoroEditorWidgetTests LABELS "native")
horo_register_catch_test(HoroEditorSequenceTimelineTests LABELS "native")
horo_register_catch_test(HoroEditorSequenceDocumentViewTests LABELS "native;headless;editor")
horo_register_catch_test(HoroEditorUiComponentsRenderTests LABELS "native"
    LINUX_ISOLATED_PROFILE editor-widgets
    LINUX_FOCUSED_SOURCES unit/editor/EditorUiComponentsRenderTests.cpp)

add_executable(HoroEditorAccessibilityContrastViewTests unit/editor/AccessibilityContrastViewTests.cpp)
target_include_directories(HoroEditorAccessibilityContrastViewTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroEditorAccessibilityContrastViewTests PRIVATE HoroEditorAccessibilityContrastViewInternal
    HoroEngine::EditorDesignSystem)
horo_register_catch_test(HoroEditorAccessibilityContrastViewTests LINUX_FOCUSED LINUX_ISOLATED_PROFILE editor-widgets
    LABELS "unit;editor;accessibility;headless;sonar-coverage")

add_executable(HoroEditorWorkspaceToolbarTests unit/editor/WorkspaceToolbarTests.cpp)
target_include_directories(HoroEditorWorkspaceToolbarTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroEditorWorkspaceToolbarTests PRIVATE HoroEditorWorkspaceToolbarInternal
    HoroEditorControlMetadataInternal HoroEngine::EditorUiLayout HoroEngine::EditorTheme HoroEngine::EditorLocalization HoroThirdParty::ImGui)
horo_register_catch_test(HoroEditorWorkspaceToolbarTests LINUX_FOCUSED LINUX_ISOLATED_PROFILE editor-widgets
    LABELS "native;unit;editor;headless;toolbar")

if(HORO_EDITOR_WIDGETS_ONLY)
    include(cmake/HoroEditorThemeLiveReloadTests.cmake)
    include(cmake/HoroInputPresentationTests.cmake)
    include(cmake/HoroEditorStatusBarTests.cmake)
endif()
