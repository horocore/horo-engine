if(NOT (WIN32 OR (UNIX AND NOT APPLE AND NOT ANDROID)))
    message(FATAL_ERROR "The desktop Vulkan renderer profile requires Windows or Linux")
endif()

include(HoroRenderBuildProfile)
include(HoroRendererCoreDependencies)
horo_populate_renderer_vulkan_headers()
horo_add_native_renderer_profile(HoroRenderVulkan runtime/renderer/modules/vulkan/Targets.cmake
    cmake/HoroRenderVulkanTests.cmake
    FRONTEND_TESTS
    DEPENDENCIES HoroRenderVulkanExternalImagesInterface HoroRenderVulkanHostInterface HoroRenderExternalImagesInterface
        HoroRenderGraphContentsInternal Vulkan-Headers)
