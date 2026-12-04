include("${CMAKE_CURRENT_LIST_DIR}/RenderResourceIdentityTargets.cmake")

add_library(HoroRenderSurface STATIC ${HORO_RENDER_SURFACE_SOURCES})
add_library(HoroEngine::RenderSurface ALIAS HoroRenderSurface)
target_compile_features(HoroRenderSurface PUBLIC cxx_std_20)
target_link_libraries(HoroRenderSurface PUBLIC HoroEngine::Foundation HoroEngine::RenderResourceIdentity)
