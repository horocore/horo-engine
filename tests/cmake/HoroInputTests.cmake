include(cmake/HoroInputPresentationTests.cmake)

add_executable(HoroInputTests
    unit/runtime/input/GameplayInputFrameTests.cpp
    unit/runtime/input/InputTests.cpp
    unit/runtime/input/InputRebindingTests.cpp
    unit/runtime/input/RawAxisCaptureTests.cpp
    unit/runtime/input/InputCollectionTests.cpp
    support/AllocationProbe.cpp
    unit/runtime/input/InputContextTests.cpp
    unit/runtime/input/TextInputTests.cpp)
target_include_directories(HoroInputTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroInputTests PRIVATE HoroEngine::Input)
horo_register_catch_test(HoroInputTests LABELS "native")

add_executable(HoroWorkspaceHistoryShortcutTests unit/editor/WorkspaceHistoryShortcutTests.cpp)
target_link_libraries(HoroWorkspaceHistoryShortcutTests PRIVATE HoroEditorInputActionsInternal)
horo_register_catch_test(HoroWorkspaceHistoryShortcutTests LABELS "unit;editor;input;headless")

add_executable(HoroInputAccessibilityTests
    unit/runtime/InputAccessibilityTests.cpp
    unit/runtime/InputGyroscopeTests.cpp
    unit/runtime/InputAccessibilityRouterTests.cpp
    support/AllocationProbe.cpp)
target_include_directories(HoroInputAccessibilityTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroInputAccessibilityTests PRIVATE HoroEngine::Input nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroInputAccessibilityTests LABELS "unit;input;accessibility;headless")

add_executable(HoroInputAccessibilityPublicHeaderConsumer support/InputAccessibilityPublicHeaderConsumer.cpp)
target_link_libraries(HoroInputAccessibilityPublicHeaderConsumer PRIVATE HoroEngine::Input)
add_test(NAME HoroInputAccessibilityPublicHeaderConsumer COMMAND HoroInputAccessibilityPublicHeaderConsumer)
set_tests_properties(HoroInputAccessibilityPublicHeaderConsumer PROPERTIES LABELS "unit;input;accessibility;headless;public_headers")
