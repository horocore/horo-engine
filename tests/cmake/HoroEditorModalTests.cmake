add_executable(HoroEditorModalHostTests unit/editor/EditorModalHostTests.cpp)
target_link_libraries(HoroEditorModalHostTests PRIVATE HoroEngine::EditorModalHost HoroEditorGuiLiveApi)
add_dependencies(HoroEditorModalHostTests HoroEditorModalHostPublicHeaderConsumer)

add_executable(HoroGameplayBehaviorFilenameModalStateTests unit/editor/GameplayBehaviorFilenameModalStateTests.cpp)
target_include_directories(HoroGameplayBehaviorFilenameModalStateTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroGameplayBehaviorFilenameModalStateTests PRIVATE HoroEditorGameplayBehaviorAuthoringInternal)

if(TARGET HoroEditorGameplayBehaviorModalInternal)
    add_executable(HoroGameplayBehaviorModalPresentationTests unit/editor/GameplayBehaviorModalPresentationTests.cpp)
    target_include_directories(HoroGameplayBehaviorModalPresentationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HoroGameplayBehaviorModalPresentationTests PRIVATE
        HoroEditorGameplayBehaviorModalInternal HoroEngine::EditorSettings)
    horo_register_catch_test(HoroGameplayBehaviorModalPresentationTests LABELS "native;headless;behavior")
endif()

if(TARGET HoroEditorPrefabReviewModalInternal)
    add_executable(HoroPrefabReviewModalTests unit/editor/PrefabReviewModalTests.cpp)
    target_include_directories(HoroPrefabReviewModalTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HoroPrefabReviewModalTests PRIVATE HoroEditorPrefabReviewModalInternal HoroEngine::EditorSettings)
    horo_register_catch_test(HoroPrefabReviewModalTests LABELS "native;headless;prefab")
endif()

add_executable(HoroBuildReleaseModalSessionTests unit/editor/BuildReleaseModalSessionTests.cpp)
target_link_libraries(HoroBuildReleaseModalSessionTests PRIVATE HoroEditorBuildReleaseModalSessionInternal)

if(HORO_ISOLATED_BUILD_MODULE)
    foreach(test IN ITEMS HoroEditorModalHostTests HoroGameplayBehaviorFilenameModalStateTests HoroBuildReleaseModalSessionTests)
        horo_register_catch_test(${test} LABELS "native")
    endforeach()
endif()
