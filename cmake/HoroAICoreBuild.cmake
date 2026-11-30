horo_add_isolated_sources(
    runtime/ai/SceneModelTargets.cmake
    runtime/ai/CoreTargets.cmake)
horo_verify_isolated_links(HoroAI HoroAISceneModel HoroFoundation)
horo_add_isolated_tests(cmake/HoroAICoreTests.cmake)
