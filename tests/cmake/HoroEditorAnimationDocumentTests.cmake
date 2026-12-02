add_executable(HoroAnimationDocumentTests
    support/AllocationProbe.cpp
    unit/editor/AnimationGraphDocumentTests.cpp)
target_include_directories(HoroAnimationDocumentTests PRIVATE support)
target_link_libraries(HoroAnimationDocumentTests PRIVATE
    HoroEngine::EditorAnimationDocument HoroEngine::EditorSemanticHistory)
add_dependencies(HoroAnimationDocumentTests
    HoroEditorAnimationDocumentPublicHeaderConsumer HoroEditorSemanticHistoryPublicHeaderConsumer)
horo_register_catch_test(HoroAnimationDocumentTests LABELS "unit;animation;editor;headless"
    WINDOWS_FOCUSED_OWNER HoroEditorAnimationDocument
    LINUX_FOCUSED_SOURCES unit/editor/AnimationGraphDocumentTests.cpp)
