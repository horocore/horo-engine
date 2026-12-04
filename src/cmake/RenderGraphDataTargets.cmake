include("${CMAKE_CURRENT_LIST_DIR}/RenderSurfaceTargets.cmake")

add_library(HoroRenderGraphData STATIC ${HORO_RENDER_GRAPH_DATA_SOURCES})
add_library(HoroEngine::RenderGraphData ALIAS HoroRenderGraphData)
target_compile_features(HoroRenderGraphData PUBLIC cxx_std_20)
target_link_libraries(HoroRenderGraphData PUBLIC HoroEngine::Foundation HoroEngine::RenderSurface)
