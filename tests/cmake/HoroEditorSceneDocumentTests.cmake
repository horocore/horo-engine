add_executable(HoroSceneDocumentCoreTests
    unit/editor/SceneDocumentEditingTests.cpp
    unit/editor/SceneDocumentDuplicateIdentityTests.cpp
    unit/editor/SceneDocumentReviewTests.cpp
    unit/editor/NavigationInspectorTests.cpp)
target_include_directories(HoroSceneDocumentCoreTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroSceneDocumentCoreTests PRIVATE HoroEngine::EditorSceneDocument
    HoroEngine::EditorNavigationEditPreparation HoroEngine::SceneSource)
if(TARGET HoroEditorPhysicsEditPreparation)
    target_sources(HoroSceneDocumentCoreTests PRIVATE
        unit/editor/PhysicsInspectorTests.cpp
        unit/editor/ColliderEditingTests.cpp)
    target_link_libraries(HoroSceneDocumentCoreTests PRIVATE HoroEngine::EditorPhysicsEditPreparation)
endif()
horo_register_catch_test(HoroSceneDocumentCoreTests LABELS "unit;editor;headless;ci-windows;sonar-coverage")

add_executable(HoroSceneDocumentPersistenceTests
    unit/editor/SceneDocumentPersistenceTests.cpp
    unit/editor/SceneDocumentRecoveryPathTests.cpp
    unit/editor/SceneDocumentAudioPersistenceTests.cpp
    unit/editor/SceneDocumentTriggerVolumePersistenceTests.cpp
    unit/editor/SceneDocumentGameplayPersistenceTests.cpp
    unit/editor/SceneDocumentComparisonPersistenceTests.cpp
    unit/editor/SceneDocumentPersistenceTestSupport.cpp)
target_link_libraries(HoroSceneDocumentPersistenceTests PRIVATE
    HoroEngine::EditorScenePersistence HoroEngine::SceneSource HoroEngine::ProjectMutationGuard HoroEngine::PlatformFileStorage)
add_dependencies(HoroSceneDocumentPersistenceTests HoroEditorDocumentRecoveryPublicHeaderConsumer)
horo_register_catch_test(HoroSceneDocumentPersistenceTests LABELS "native")
