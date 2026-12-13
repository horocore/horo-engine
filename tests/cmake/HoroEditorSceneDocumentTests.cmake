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

add_executable(HoroCharacterSetupJourneyTests
    unit/editor/CharacterSetupJourneyTests.cpp
    unit/editor/SceneDocumentPersistenceTestSupport.cpp)
target_compile_features(HoroCharacterSetupJourneyTests PRIVATE cxx_std_20)
target_compile_definitions(HoroCharacterSetupJourneyTests PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
target_link_libraries(HoroCharacterSetupJourneyTests PRIVATE
    HoroEngine::EditorSceneDocument HoroEngine::EditorScenePersistence HoroEngine::EditorSceneRuntimeConversion
    HoroEngine::SceneSource HoroEngine::SceneCook HoroEngine::ProjectMutationGuard HoroEngine::PlatformFileStorage
    HoroEngine::Physics HoroEngine::PhysicsSceneIntegration HoroEngine::Runtime HoroEngine::Platform)
horo_register_catch_test(HoroCharacterSetupJourneyTests LABELS "unit;editor;physics;character;headless")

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

add_executable(HoroEditorPhysicsDebugTests
    unit/editor/PhysicsDebugGeometryTests.cpp
    unit/editor/PhysicsDebugSelectionTests.cpp
    unit/editor/CharacterDebugGeometryTests.cpp
    support/AllocationProbe.cpp)
target_compile_features(HoroEditorPhysicsDebugTests PRIVATE cxx_std_20)
target_compile_definitions(HoroEditorPhysicsDebugTests PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
target_include_directories(HoroEditorPhysicsDebugTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroEditorPhysicsDebugTests PRIVATE HoroEditorPhysicsDebugInternal)
horo_register_catch_test(HoroEditorPhysicsDebugTests LABELS "unit;editor;physics;headless")

add_executable(HoroPhysicsMaterialEditSessionTests unit/editor/PhysicsMaterialEditSessionTests.cpp)
target_link_libraries(HoroPhysicsMaterialEditSessionTests PRIVATE HoroEditorPhysicsMaterialInternal)
horo_register_catch_test(HoroPhysicsMaterialEditSessionTests LABELS "unit;editor;physics;headless")

add_executable(HoroPhysicsSimulationControlTests unit/editor/PhysicsSimulationControlTests.cpp)
target_compile_definitions(HoroPhysicsSimulationControlTests PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
target_link_libraries(HoroPhysicsSimulationControlTests PRIVATE HoroEditorPhysicsSimulationInternal)
horo_register_catch_test(HoroPhysicsSimulationControlTests LABELS "unit;editor;physics;headless")

add_executable(HoroPhysicsDefaultsJourneyTests unit/editor/PhysicsDefaultsJourneyTests.cpp)
target_compile_definitions(HoroPhysicsDefaultsJourneyTests PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
target_include_directories(HoroPhysicsDefaultsJourneyTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroPhysicsDefaultsJourneyTests PRIVATE
    HoroEngine::EditorCollisionSettings HoroEngine::EditorNativeAssetRegistrySource HoroEngine::SceneSource
    HoroEngine::ProjectMutationGuard HoroEngine::PlatformFileStorage HoroEngine::PlatformProjectReadFiles
    HoroEngine::Physics HoroEngine::PhysicsSceneIntegration HoroEngine::Runtime HoroEngine::Platform nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroPhysicsDefaultsJourneyTests LABELS "unit;editor;physics;headless")
