add_executable(HoroEditorPrefabHierarchyTests unit/editor/PrefabHierarchyProjectionTests.cpp)
target_link_libraries(HoroEditorPrefabHierarchyTests PRIVATE HoroEditorPrefabHierarchy HoroEngine::EditorSceneDocument)
add_dependencies(HoroEditorPrefabHierarchyTests HoroScenePrefabProjectionPublicHeaderConsumer)
horo_register_catch_test(HoroEditorPrefabHierarchyTests LABELS "editor;prefab;headless")

if(TARGET HoroEditorPrefabSourceCapture)
    add_executable(HoroEditorPrefabSourceCaptureTests unit/editor/PrefabHierarchySourcesTests.cpp)
    target_link_libraries(HoroEditorPrefabSourceCaptureTests PRIVATE
        HoroEditorPrefabSourceCapture HoroEngine::EditorSceneDocument HoroEngine::SceneSource HoroEngine::PlatformFileStorage)
    horo_register_catch_test(HoroEditorPrefabSourceCaptureTests LABELS "editor;prefab;headless")
endif()
