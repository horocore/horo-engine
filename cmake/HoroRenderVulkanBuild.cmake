if(NOT (WIN32 OR (UNIX AND NOT APPLE)))
    message(FATAL_ERROR "The Vulkan renderer profile requires Windows, Linux, or an Android NDK target")
endif()

include(HoroRenderBuildProfile)
include(HoroRendererCoreDependencies)
horo_populate_renderer_vulkan_headers()
horo_add_native_renderer_profile(HoroRenderVulkan runtime/renderer/modules/vulkan/Targets.cmake
    cmake/HoroRenderVulkanTests.cmake
    FRONTEND_TESTS
    DEPENDENCIES HoroRenderVulkanExternalImagesInterface HoroRenderVulkanHostInterface HoroRenderExternalImagesInterface
        HoroRenderGraphContentsInternal Vulkan-Headers)
