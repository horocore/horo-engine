add_executable(HoroEditorModalHostTests unit/editor/EditorModalHostTests.cpp)
target_link_libraries(HoroEditorModalHostTests PRIVATE HoroEngine::EditorModalHost HoroEditorGuiLiveApi)
add_dependencies(HoroEditorModalHostTests HoroEditorModalHostPublicHeaderConsumer)

if(TARGET HoroEditorXrSetupModalInternal)
    add_executable(HoroEditorXrSetupModalTests unit/editor/EditorXrSetupModalTests.cpp)
    target_link_libraries(HoroEditorXrSetupModalTests PRIVATE
        HoroEditorXrSetupModalInternal HoroEngine::EditorSettings HoroEngine::EditorTheme HoroEngine::XRRuntime
        HoroThirdParty::ImGui)
    horo_register_catch_test(HoroEditorXrSetupModalTests LABELS "unit;editor;xr;headless")
endif()

add_executable(HoroGameplayBehaviorFilenameModalStateTests unit/editor/GameplayBehaviorFilenameModalStateTests.cpp)
target_include_directories(HoroGameplayBehaviorFilenameModalStateTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroGameplayBehaviorFilenameModalStateTests PRIVATE HoroEditorGameplayBehaviorAuthoringInternal)

if(TARGET HoroEditorGameplayBehaviorModalInternal)
    add_executable(HoroGameplayBehaviorModalPresentationTests unit/editor/GameplayBehaviorModalPresentationTests.cpp)
    target_include_directories(HoroGameplayBehaviorModalPresentationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HoroGameplayBehaviorModalPresentationTests PRIVATE
        HoroEditorGameplayBehaviorModalInternal HoroEditorFormRowsInternal HoroEngine::EditorSettings)
    horo_register_catch_test(HoroGameplayBehaviorModalPresentationTests LABELS "native;headless;behavior")
endif()

if(TARGET HoroEditorPrefabReviewModalInternal)
    add_executable(HoroPrefabReviewModalTests unit/editor/PrefabReviewModalTests.cpp)
    target_include_directories(HoroPrefabReviewModalTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HoroPrefabReviewModalTests PRIVATE HoroEditorPrefabReviewModalInternal
        HoroEditorGuiContext HoroEngine::EditorDesignSystem HoroEngine::EditorSettings)
    horo_register_catch_test(HoroPrefabReviewModalTests LABELS "native;headless;prefab")
endif()

if(TARGET HoroEditorPrefabCreationModalInternal)
    add_executable(HoroPrefabCreationModalTests unit/editor/PrefabCreationModalTests.cpp)
    target_compile_definitions(HoroPrefabCreationModalTests PRIVATE
        HORO_TEST_LOCALIZATION_DIR="${PROJECT_SOURCE_DIR}/assets/localization/editor")
    target_link_libraries(HoroPrefabCreationModalTests PRIVATE HoroEditorPrefabCreationModalInternal
        HoroEngine::EditorSettings HoroEngine::EditorTheme)
    horo_register_catch_test(HoroPrefabCreationModalTests LABELS "native;headless;editor;prefab")
endif()

if(TARGET HoroEditorSourceDocumentCloseModalInternal)
    add_executable(HoroSourceDocumentCloseModalPresentationTests unit/editor/SourceDocumentCloseModalPresentationTests.cpp)
    target_include_directories(HoroSourceDocumentCloseModalPresentationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HoroSourceDocumentCloseModalPresentationTests PRIVATE HoroEditorSourceDocumentCloseModalInternal
        HoroEngine::EditorSettings HoroEngine::EditorTheme)
    horo_register_catch_test(HoroSourceDocumentCloseModalPresentationTests LABELS "native;headless;editor;source")
endif()

if(TARGET HoroEditorSaveLoadManagerModalInternal)
    add_executable(HoroEditorSaveLoadManagerModalTests unit/editor/EditorSaveLoadManagerModalTests.cpp)
    target_compile_definitions(HoroEditorSaveLoadManagerModalTests PRIVATE
        HORO_TEST_LOCALIZATION_DIR="${PROJECT_SOURCE_DIR}/assets/localization/editor")
    target_link_libraries(HoroEditorSaveLoadManagerModalTests PRIVATE
        HoroEditorSaveLoadManagerModalInternal HoroEditorPlaySaveBindingInternal HoroEditorGuiContext
        HoroEngine::EditorSettings HoroEngine::EditorTheme)
    horo_register_catch_test(HoroEditorSaveLoadManagerModalTests LABELS "native;headless;editor;save")
endif()

if(TARGET HoroEditorSceneConflictCompareModalInternal)
    add_executable(HoroSceneConflictCompareModalTests unit/editor/SceneConflictCompareModalTests.cpp)
    target_compile_definitions(HoroSceneConflictCompareModalTests PRIVATE
        HORO_TEST_LOCALIZATION_DIR="${PROJECT_SOURCE_DIR}/assets/localization/editor")
    target_link_libraries(HoroSceneConflictCompareModalTests PRIVATE
        HoroEditorSceneConflictCompareModalInternal HoroEditorGuiContext HoroEngine::EditorSettings HoroEngine::EditorTheme)
    horo_register_catch_test(HoroSceneConflictCompareModalTests LABELS "native;headless;editor;scene")
endif()

add_executable(HoroBuildReleaseModalSessionTests unit/editor/BuildReleaseModalSessionTests.cpp)
target_link_libraries(HoroBuildReleaseModalSessionTests PRIVATE HoroEditorBuildReleaseModalSessionInternal)

if(HORO_ISOLATED_BUILD_MODULE)
    foreach(test IN ITEMS HoroEditorModalHostTests HoroGameplayBehaviorFilenameModalStateTests HoroBuildReleaseModalSessionTests)
        horo_register_catch_test(${test} LABELS "native")
    endforeach()
endif()
