add_subdirectory(extensions/asset-importer-basic)
add_subdirectory(extensions/gui-form-basic)

add_executable(HoroGuardCoverSample
    gameplay-ai/host/GuardCover.cpp
    gameplay-ai/host/GuardCoverSample.cpp)
target_compile_features(HoroGuardCoverSample PRIVATE cxx_std_20)
target_link_libraries(HoroGuardCoverSample PRIVATE HoroEngine::GameplayAiIntegration
    HoroEngine::Physics HoroEngine::RuntimeSceneCore HoroEngine::RuntimeSceneDefinition)
target_compile_definitions(HoroGuardCoverSample PRIVATE HORO_GUARD_COVER_NATIVE_PHYSICS=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
if(HORO_BUILD_PHYSICS_NATIVE)
    target_link_libraries(HoroGuardCoverSample PRIVATE HoroEngine::AISightIntegration)
endif()

if(BUILD_TESTING)
    add_test(NAME HoroGuardCoverSample COMMAND HoroGuardCoverSample)
    set_tests_properties(HoroGuardCoverSample PROPERTIES LABELS "examples;gameplay;ai;headless")
endif()

add_executable(HoroSaveGameSample save-game/SaveGameSample.cpp)
target_compile_features(HoroSaveGameSample PRIVATE cxx_std_20)
target_link_libraries(HoroSaveGameSample PRIVATE HoroEngine::SaveTestCompositions HoroEngine::SaveManagerProjection)
if(BUILD_TESTING)
    add_test(NAME HoroSaveGameSample COMMAND HoroSaveGameSample)
    set_tests_properties(HoroSaveGameSample PROPERTIES LABELS "examples;runtime;save;headless")
endif()

add_executable(HoroCharacterFirstPersonSample character/FirstPerson.cpp)
target_compile_features(HoroCharacterFirstPersonSample PRIVATE cxx_std_20)
target_link_libraries(HoroCharacterFirstPersonSample PRIVATE HoroEngine::Physics)
if(BUILD_TESTING)
    add_test(NAME HoroCharacterFirstPersonSample COMMAND HoroCharacterFirstPersonSample)
    set_tests_properties(HoroCharacterFirstPersonSample PROPERTIES
        LABELS "examples;physics;character;headless" TIMEOUT 30 SKIP_RETURN_CODE 77)
endif()
