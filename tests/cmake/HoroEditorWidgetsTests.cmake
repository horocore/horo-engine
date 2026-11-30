add_executable(HoroEditorWidgetTests unit/editor/ActivityButtonIdentityTests.cpp)
target_link_libraries(HoroEditorWidgetTests PRIVATE HoroEngine::EditorDesignSystem)

add_executable(HoroEditorSequenceTimelineTests unit/editor/SequenceTimelineRenderTests.cpp)
target_link_libraries(HoroEditorSequenceTimelineTests PRIVATE HoroEngine::EditorSequenceTimeline)
add_dependencies(HoroEditorSequenceTimelineTests
    HoroCinematicSequenceAssetPublicHeaderConsumer HoroEditorSequenceTimelineModelPublicHeaderConsumer
    HoroEditorSequenceTimelinePublicHeaderConsumer)

add_executable(HoroEditorUiComponentsRenderTests
        unit/editor/EditorUiComponentsRenderTests.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroEditorUiComponentsRenderTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorUiComponentsRenderTests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(HoroEditorUiComponentsRenderTests
    PRIVATE HoroEngine::EditorDesignSystem HoroEditorControlMetadataInternal)

horo_register_catch_test(HoroEditorWidgetTests LABELS "native")
horo_register_catch_test(HoroEditorSequenceTimelineTests LABELS "native")
horo_register_catch_test(HoroEditorUiComponentsRenderTests LABELS "native")

if(HORO_EDITOR_WIDGETS_ONLY)
    include(cmake/HoroInputPresentationTests.cmake)
endif()
