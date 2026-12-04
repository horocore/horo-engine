# Dedicated non-installed external-allocation handoff; native source subclasses stay in
# selected backend adapters and no repository-wide source include root is exported.
add_library(HoroRenderExternalImagesInterface INTERFACE)
target_include_directories(HoroRenderExternalImagesInterface INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/external_images/include>")
target_link_libraries(HoroRenderExternalImagesInterface INTERFACE HoroEngine::RenderApi)

# Backend-neutral proof only; native state and submission publication remain with the concrete backend.
add_library(HoroRenderGraphContentsInternal INTERFACE)
target_include_directories(HoroRenderGraphContentsInternal INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/graph_contents/include>")
target_link_libraries(HoroRenderGraphContentsInternal INTERFACE HoroEngine::RenderApi)
