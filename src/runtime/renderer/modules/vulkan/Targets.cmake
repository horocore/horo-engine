# Concrete hosts receive only deliberate native seams, never repository-wide src visibility.
add_library(HoroRenderVulkanHostInterface INTERFACE)
set(_horo_vulkan_host_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/vulkan-host")
file(MAKE_DIRECTORY "${_horo_vulkan_host_headers}")
foreach(_horo_vulkan_host_header IN ITEMS VulkanBackendModule.h VulkanRenderBackendErrors.h VulkanEditorGraphicsBridge.h
        VulkanHostGraphicsRequirements.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${_horo_vulkan_host_header}"
        "${_horo_vulkan_host_headers}/${_horo_vulkan_host_header}")
endforeach()
target_include_directories(HoroRenderVulkanHostInterface INTERFACE "${_horo_vulkan_host_headers}")
target_link_libraries(HoroRenderVulkanHostInterface INTERFACE HoroEngine::RenderApi Vulkan::Headers)
add_library(HoroRenderVulkanExternalImagesInterface INTERFACE)
target_include_directories(HoroRenderVulkanExternalImagesInterface INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/../../vulkan_external/include>")
target_link_libraries(HoroRenderVulkanExternalImagesInterface INTERFACE HoroRenderExternalImagesInterface Vulkan::Headers)
set(_horo_vulkan_sources
    VulkanAdapterDiscovery.cpp
    VulkanBackendModule.cpp
    VulkanNativeIdentity.cpp
    VulkanPresentationRuntime.cpp
    VulkanNativeRuntime.cpp
    VulkanResourceConversions.cpp
    VulkanResourceRuntime.cpp
    VulkanShaderRuntime.cpp
    VulkanVfxGpuCommands.cpp
    VulkanVfxGpuDraw.cpp
    VulkanVfxGpuGraphDelegation.cpp
    VulkanVfxGpuHandoff.cpp
    VulkanVfxGpuPrograms.cpp
    VulkanVfxGpuReadback.cpp
    VulkanVfxGpuRuntime.cpp
    VulkanVfxGpuSimulation.cpp
    VulkanPipelineResources.cpp
    VulkanMaterialResources.cpp
    VulkanCommandRuntime.cpp
    VulkanCommandSubmission.cpp
    VulkanCommandTiming.cpp
    VulkanGraphRuntime.cpp
    VulkanGuiPreparation.cpp
    VulkanGuiCommands.cpp
    VulkanGraphPreparation.cpp
    VulkanGraphCommands.cpp
    VulkanStereoCoverageRuntime.cpp
    VulkanReconstructionRuntime.cpp
    VulkanUiPaintKernel.cpp
    VulkanUiPaintCommands.cpp
    VulkanMaterialCommands.cpp
    VulkanMaterialGraph.cpp
    VulkanVfxCommands.cpp
    VulkanMultiviewEncoding.cpp
    VulkanMultiviewPreparation.cpp
    VulkanGraphBarriers.cpp
    VulkanRenderBackend.cpp
    VulkanBackendAdmission.cpp
    VulkanHostGraphicsRequirements.cpp
    VulkanRenderBackendErrors.cpp
)
list(TRANSFORM _horo_vulkan_sources PREPEND "${CMAKE_CURRENT_LIST_DIR}/")
add_library(HoroRenderVulkan STATIC ${_horo_vulkan_sources})
add_library(HoroEngine::RenderVulkan ALIAS HoroRenderVulkan)

target_compile_features(HoroRenderVulkan PUBLIC cxx_std_20)
target_link_libraries(HoroRenderVulkan
        PUBLIC HoroEngine::RenderBackendRegistry
        PRIVATE Vulkan::Headers HoroRenderVulkanExternalImagesInterface HoroRenderVulkanHostInterface HoroRenderGraphContentsInternal
)
