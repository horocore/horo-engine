# Backend-neutral graph libraries shared by the full and isolated builds.
include(cmake/RenderSurfaceTargets.cmake)

add_library(HoroRenderGraphData STATIC ${HORO_RENDER_GRAPH_DATA_SOURCES})
add_library(HoroEngine::RenderGraphData ALIAS HoroRenderGraphData)
target_compile_features(HoroRenderGraphData PUBLIC cxx_std_20)
target_link_libraries(HoroRenderGraphData PUBLIC HoroEngine::Foundation HoroEngine::RenderSurface)

add_library(HoroRenderGraphInspection STATIC
    runtime/renderer/api/RenderGraphInspection.cpp
    runtime/renderer/api/RenderGraphInspectionErrors.cpp
    runtime/renderer/api/RenderGraphInspectionExport.cpp)
add_library(HoroEngine::RenderGraphInspection ALIAS HoroRenderGraphInspection)
target_compile_features(HoroRenderGraphInspection PUBLIC cxx_std_20)
target_link_libraries(HoroRenderGraphInspection PUBLIC HoroEngine::RenderGraphData)
