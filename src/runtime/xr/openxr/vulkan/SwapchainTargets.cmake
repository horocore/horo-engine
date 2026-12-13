# Shared official Vulkan swapchain translator; editor-only graph composition is added by its own host graph.
add_library(HoroXROpenXRVulkanHostInterface INTERFACE)
target_include_directories(HoroXROpenXRVulkanHostInterface INTERFACE "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/host>")
target_compile_definitions(HoroXROpenXRVulkanHostInterface INTERFACE XR_USE_GRAPHICS_API_VULKAN)
target_link_libraries(HoroXROpenXRVulkanHostInterface INTERFACE
    HoroXROpenXRHostInterface HoroRenderVulkanExternalImagesInterface HoroRenderVulkanHostInterface)

add_library(HoroXROpenXRVulkan STATIC "${CMAKE_CURRENT_LIST_DIR}/OpenXRVulkanSwapchain.cpp")
target_link_libraries(HoroXROpenXRVulkan PRIVATE HoroXROpenXRVulkanHostInterface
    HoroEngine::XROpenXR HoroEngine::RenderFrontend HoroEngine::RenderVulkan)
target_compile_features(HoroXROpenXRVulkan PRIVATE cxx_std_20)
