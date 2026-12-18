target_sources(HoroPrefabAuthoringPublicHeaderConsumer PRIVATE support/PrefabValueOverridePublicContract.cpp)
target_sources(HoroSceneSourceModelPublicHeaderConsumer PRIVATE
    support/SceneGameplayPayloadPublicContract.cpp
    support/ScenePresentationPublicContract.cpp
)

add_executable(HoroPrefabTests
        unit/runtime/prefab/PrefabComponentResolutionTests.cpp
        unit/runtime/prefab/PrefabComponentCodecTests.cpp
        unit/runtime/prefab/PrefabComponentSchemaTests.cpp
        unit/runtime/prefab/PrefabDependencyGraphTests.cpp
        unit/runtime/prefab/PrefabDiagnosticsTests.cpp
        unit/runtime/prefab/PrefabDebugSnapshotTests.cpp
        unit/runtime/prefab/PrefabDocumentTests.cpp
        unit/runtime/prefab/PrefabDocumentSerializationTests.cpp
        unit/runtime/prefab/PrefabIdentityTests.cpp
        unit/runtime/prefab/PrefabLimitsTests.cpp
        unit/runtime/prefab/PrefabSceneIdentityRemapTests.cpp
        unit/runtime/prefab/PrefabSourceResolverTests.cpp
        unit/runtime/prefab/PrefabValueOverrideTests.cpp
        unit/runtime/prefab/PrefabOverrideReloadTests.cpp
        unit/runtime/prefab/PrefabHierarchyOverrideTests.cpp
)
target_compile_features(HoroPrefabTests PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabTests PRIVATE HoroEngine::PrefabAuthoring nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroPrefabTests LABELS "unit;prefab;headless")

add_executable(HoroSceneSourceTests
        unit/scene/PhysicsSurfaceSourceTests.cpp
        unit/scene/SceneSourceTests.cpp
        unit/scene/CharacterSceneSourceTests.cpp
        unit/scene/NavigationSceneSourceTests.cpp
)
target_compile_features(HoroSceneSourceTests PRIVATE cxx_std_20)
target_include_directories(HoroSceneSourceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroSceneSourceTests PRIVATE HoroEngine::SceneSource Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroSceneSourceTests LABELS "unit;scene;serialization;headless")
add_test(NAME HoroCharacterWirePropertyFuzzTests COMMAND HoroSceneSourceTests "[character-property]")
set_tests_properties(HoroCharacterWirePropertyFuzzTests PROPERTIES LABELS "unit;scene;character;property;fuzz;headless" TIMEOUT 90 RUN_SERIAL TRUE)
add_dependencies(HoroSceneSourceTests HoroSceneSourcePublicHeaderConsumer HoroSceneSourceModelPublicHeaderConsumer
    HoroGameplayAuthoringModelPublicHeaderConsumer HoroScenePrimitiveValuesPublicHeaderConsumer)

add_executable(HoroPrefabComponentProjectionTests unit/scene/PrefabBuiltinProjectionTests.cpp)
target_link_libraries(HoroPrefabComponentProjectionTests PRIVATE HoroEngine::PrefabComponentProjection HoroSceneSourceCodecInternal)
add_dependencies(HoroPrefabComponentProjectionTests
    HoroPrefabComponentProjectionPublicHeaderConsumer HoroRuntimeSceneDefinitionPublicHeaderConsumer)
horo_register_catch_test(HoroPrefabComponentProjectionTests LABELS "unit;scene;prefab;headless")

include(cmake/HoroSceneConversionTests.cmake)
include(cmake/HoroEditorSceneRuntimeConversionTests.cmake)
include(cmake/HoroGameplayTypeIdentityTests.cmake)
