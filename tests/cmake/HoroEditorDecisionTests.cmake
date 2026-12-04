add_executable(HoroEditorDecisionGraphModelTests unit/editor/DecisionGraphModelTests.cpp)
target_link_libraries(HoroEditorDecisionGraphModelTests PRIVATE HoroEditorDecisionGraphModelInternal)
horo_register_catch_test(HoroEditorDecisionGraphModelTests LABELS "unit;editor;ai;headless;ci-windows;sonar-coverage"
    WINDOWS_FOCUSED_OWNER HoroEditorDecisionGraphModelInternal LINUX_FOCUSED)

add_executable(HoroEditorDecisionGraphHistoryTests unit/editor/DecisionGraphDocumentHistoryTests.cpp)
target_link_libraries(HoroEditorDecisionGraphHistoryTests PRIVATE HoroEditorDecisionGraphHistoryInternal
    HoroEditorDecisionGraphModelInternal)
horo_register_catch_test(HoroEditorDecisionGraphHistoryTests LABELS "unit;editor;ai;headless;ci-windows;sonar-coverage"
    WINDOWS_FOCUSED_OWNER HoroEditorDecisionGraphHistoryInternal LINUX_FOCUSED)

if(TARGET HoroEditorDecisionAuthoringViewInternal)
    add_executable(HoroEditorDecisionAuthoringViewRenderTests unit/editor/DecisionGraphAuthoringViewRenderTests.cpp)
    target_include_directories(HoroEditorDecisionAuthoringViewRenderTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HoroEditorDecisionAuthoringViewRenderTests PRIVATE HoroEditorDecisionAuthoringViewInternal
        HoroEngine::EditorTheme HoroEngine::EditorLocalization)
    horo_register_catch_test(HoroEditorDecisionAuthoringViewRenderTests LABELS "unit;editor;ai;headless;native;sonar-coverage")
endif()

if(TARGET HoroEditorDecisionCanvasInternal)
    add_executable(HoroEditorDecisionCanvasRenderTests unit/editor/DecisionGraphCanvasRenderTests.cpp)
    target_include_directories(HoroEditorDecisionCanvasRenderTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HoroEditorDecisionCanvasRenderTests PRIVATE HoroEditorDecisionCanvasInternal
        HoroEngine::EditorTheme HoroEngine::EditorLocalization)
    horo_register_catch_test(HoroEditorDecisionCanvasRenderTests LABELS "unit;editor;ai;headless;native;sonar-coverage")
endif()

add_executable(HoroEditorDecisionLayoutStorageTests unit/editor/DecisionGraphLayoutStorageTests.cpp)
target_link_libraries(HoroEditorDecisionLayoutStorageTests PRIVATE HoroEditorDecisionLayoutStorageInternal)
horo_register_catch_test(HoroEditorDecisionLayoutStorageTests LABELS "unit;editor;ai;headless;ci-windows;sonar-coverage"
    WINDOWS_FOCUSED_OWNER HoroEditorDecisionLayoutStorageInternal)

add_executable(HoroEditorDecisionSaveJournalTests unit/editor/DecisionSaveJournalTests.cpp)
target_include_directories(HoroEditorDecisionSaveJournalTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroEditorDecisionSaveJournalTests PRIVATE HoroEditorDecisionSaveJournalInternal
    HoroEditorDecisionLayoutStorageInternal HoroEngine::PlatformFileStorage HoroEngine::ProjectMutationGuard)
horo_register_catch_test(HoroEditorDecisionSaveJournalTests LABELS "unit;editor;ai;headless;ci-windows;sonar-coverage"
    WINDOWS_FOCUSED_OWNER HoroEditorDecisionSaveJournalInternal)

if(TARGET HoroEditorBlackboardPresentationInternal)
    include(cmake/HoroEditorBlackboardPresentationTests.cmake)
endif()

if(TARGET HoroEditorBlackboardUsageReviewInternal)
    add_executable(HoroEditorBlackboardUsageReviewTests unit/editor/BlackboardUsageReviewSessionTests.cpp)
    target_link_libraries(HoroEditorBlackboardUsageReviewTests PRIVATE HoroEditorBlackboardUsageReviewInternal)
    horo_register_catch_test(HoroEditorBlackboardUsageReviewTests LABELS "unit;editor;ai;blackboard;headless;ci-windows;sonar-coverage"
        WINDOWS_FOCUSED_OWNER HoroEditorBlackboardUsageReviewInternal LINUX_FOCUSED)
endif()
