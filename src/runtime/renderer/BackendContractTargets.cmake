# Dedicated non-installed external-allocation handoff; native source subclasses stay in
# selected backend adapters and no repository-wide source include root is exported.
add_library(HoroRenderExternalImagesInterface INTERFACE)
target_include_directories(HoroRenderExternalImagesInterface INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/external_images/include>")
target_link_libraries(HoroRenderExternalImagesInterface INTERFACE HoroEngine::RenderApi)

# Backend-neutral proof only; native state and submission publication remain with the concrete backend.
add_library(HoroRenderGraphContentsInternal INTERFACE)
target_include_directories(HoroRenderGraphContentsInternal INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/graph_contents/include>")
target_link_libraries(HoroRenderGraphContentsInternal INTERFACE HoroEngine::RenderApi)
