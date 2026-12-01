add_library(HoroRenderSceneData STATIC ${HORO_RENDER_SCENE_DATA_SOURCES})
add_library(HoroEngine::RenderSceneData ALIAS HoroRenderSceneData)
target_compile_features(HoroRenderSceneData PUBLIC cxx_std_20)
target_link_libraries(HoroRenderSceneData
    PUBLIC HoroEngine::Foundation HoroEngine::MeshData HoroEngine::RenderSurface HoroEngine::RenderLightTypes)
