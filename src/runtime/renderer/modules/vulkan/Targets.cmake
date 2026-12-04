# Concrete hosts receive only deliberate native seams, never repository-wide src visibility.
add_library(HoroRenderVulkanHostInterface INTERFACE)
set(_horo_vulkan_host_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/vulkan-host")
file(MAKE_DIRECTORY "${_horo_vulkan_host_headers}")
foreach(_horo_vulkan_host_header IN ITEMS VulkanBackendModule.h VulkanRenderBackendErrors.h VulkanEditorGraphicsBridge.h
        VulkanHostGraphicsRequirements.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/modules/vulkan/${_horo_vulkan_host_header}"
        "${_horo_vulkan_host_headers}/${_horo_vulkan_host_header}")
endforeach()
target_include_directories(HoroRenderVulkanHostInterface INTERFACE "${_horo_vulkan_host_headers}")
target_link_libraries(HoroRenderVulkanHostInterface INTERFACE HoroEngine::RenderApi Vulkan::Headers)
add_library(HoroRenderVulkanExternalImagesInterface INTERFACE)
target_include_directories(HoroRenderVulkanExternalImagesInterface INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/vulkan_external/include>")
target_link_libraries(HoroRenderVulkanExternalImagesInterface INTERFACE HoroRenderExternalImagesInterface Vulkan::Headers)
add_library(HoroRenderVulkan STATIC
        runtime/renderer/modules/vulkan/VulkanAdapterDiscovery.cpp
        runtime/renderer/modules/vulkan/VulkanBackendModule.cpp
        runtime/renderer/modules/vulkan/VulkanNativeIdentity.cpp
        runtime/renderer/modules/vulkan/VulkanPresentationRuntime.cpp
        runtime/renderer/modules/vulkan/VulkanNativeRuntime.cpp
        runtime/renderer/modules/vulkan/VulkanResourceConversions.cpp
        runtime/renderer/modules/vulkan/VulkanResourceRuntime.cpp
        runtime/renderer/modules/vulkan/VulkanShaderRuntime.cpp
        runtime/renderer/modules/vulkan/VulkanVfxGpuCommands.cpp
        runtime/renderer/modules/vulkan/VulkanVfxGpuDraw.cpp
        runtime/renderer/modules/vulkan/VulkanVfxGpuGraphDelegation.cpp
        runtime/renderer/modules/vulkan/VulkanVfxGpuHandoff.cpp
        runtime/renderer/modules/vulkan/VulkanVfxGpuPrograms.cpp
        runtime/renderer/modules/vulkan/VulkanVfxGpuReadback.cpp
        runtime/renderer/modules/vulkan/VulkanVfxGpuRuntime.cpp
        runtime/renderer/modules/vulkan/VulkanVfxGpuSimulation.cpp
        runtime/renderer/modules/vulkan/VulkanPipelineResources.cpp
        runtime/renderer/modules/vulkan/VulkanMaterialResources.cpp
        runtime/renderer/modules/vulkan/VulkanCommandRuntime.cpp
        runtime/renderer/modules/vulkan/VulkanCommandSubmission.cpp
        runtime/renderer/modules/vulkan/VulkanCommandTiming.cpp
        runtime/renderer/modules/vulkan/VulkanGraphRuntime.cpp
    runtime/renderer/modules/vulkan/VulkanGuiPreparation.cpp
    runtime/renderer/modules/vulkan/VulkanGuiCommands.cpp
        runtime/renderer/modules/vulkan/VulkanGraphPreparation.cpp
        runtime/renderer/modules/vulkan/VulkanGraphCommands.cpp
        runtime/renderer/modules/vulkan/VulkanStereoCoverageRuntime.cpp
        runtime/renderer/modules/vulkan/VulkanReconstructionRuntime.cpp
        runtime/renderer/modules/vulkan/VulkanUiPaintKernel.cpp
        runtime/renderer/modules/vulkan/VulkanUiPaintCommands.cpp
        runtime/renderer/modules/vulkan/VulkanMaterialCommands.cpp
        runtime/renderer/modules/vulkan/VulkanMaterialGraph.cpp
        runtime/renderer/modules/vulkan/VulkanVfxCommands.cpp
        runtime/renderer/modules/vulkan/VulkanMultiviewEncoding.cpp
        runtime/renderer/modules/vulkan/VulkanMultiviewPreparation.cpp
        runtime/renderer/modules/vulkan/VulkanGraphBarriers.cpp
        runtime/renderer/modules/vulkan/VulkanRenderBackend.cpp
    runtime/renderer/modules/vulkan/VulkanBackendAdmission.cpp
    runtime/renderer/modules/vulkan/VulkanHostGraphicsRequirements.cpp
        runtime/renderer/modules/vulkan/VulkanRenderBackendErrors.cpp
)
add_library(HoroEngine::RenderVulkan ALIAS HoroRenderVulkan)

target_compile_features(HoroRenderVulkan PUBLIC cxx_std_20)
target_link_libraries(HoroRenderVulkan
        PUBLIC HoroEngine::RenderBackendRegistry
        PRIVATE Vulkan::Headers HoroRenderVulkanExternalImagesInterface HoroRenderVulkanHostInterface HoroRenderGraphContentsInternal
)
