add_library(HoroRenderMetal STATIC
        runtime/renderer/modules/metal/MetalCommandExecution.cpp
        runtime/renderer/modules/metal/MetalDeviceCapabilities.cpp
        runtime/renderer/modules/metal/MetalRenderBackend.cpp
        runtime/renderer/modules/metal/MetalRenderBackendErrors.cpp
        runtime/renderer/modules/metal/MetalResourceFormats.mm
        runtime/renderer/modules/metal/MetalResourcePolicy.cpp
        runtime/renderer/modules/metal/MetalResourceRuntime.mm
        runtime/renderer/modules/metal/MetalShaderResources.mm
        runtime/renderer/modules/metal/MetalMaterialGraph.mm
        runtime/renderer/modules/metal/MetalMaterialResources.mm
        runtime/renderer/modules/metal/MetalParallelRecording.mm
        runtime/renderer/modules/metal/MetalDeviceDiscovery.mm
        runtime/renderer/modules/metal/MetalDrawableAcquisition.mm
        runtime/renderer/modules/metal/MetalPresentationOutput.mm
        runtime/renderer/modules/metal/MetalSubmittedGraphQueue.mm
        runtime/renderer/modules/metal/MetalResourceGraphRuntime.mm
        runtime/renderer/modules/metal/MetalLightCullingKernel.mm
        runtime/renderer/modules/metal/ExposureGpuKernel.mm
        runtime/renderer/modules/metal/ExposureGpuJournal.mm
        runtime/renderer/modules/metal/ExposureGpuEncoding.mm
        runtime/renderer/modules/metal/MetalVfxGpuKernel.mm
        runtime/renderer/modules/metal/MetalVfxGpuPreparation.mm
        runtime/renderer/modules/metal/MetalVfxGpuJournal.mm
        runtime/renderer/modules/metal/MetalVfxGpuCompute.mm
        runtime/renderer/modules/metal/MetalVfxGpuDraw.mm
        runtime/renderer/modules/metal/MetalVfxGpuReadback.mm
        runtime/renderer/modules/metal/MetalSingleQueueSubmissions.mm
        runtime/renderer/modules/metal/MetalUiPaintKernel.mm
        runtime/renderer/modules/metal/MetalUiPaintUpload.mm
        runtime/renderer/modules/metal/MetalVfxFrameUpload.mm
        runtime/renderer/modules/metal/MetalVfxGraph.mm
        runtime/renderer/modules/metal/MetalUiPaintCommands.mm
        runtime/renderer/modules/metal/MetalLightFrameUpload.mm
        runtime/renderer/modules/metal/MetalRuntime.mm
)
add_library(HoroEngine::RenderMetal ALIAS HoroRenderMetal)

target_compile_features(HoroRenderMetal PUBLIC cxx_std_20)
target_compile_options(HoroRenderMetal PRIVATE -fobjc-arc)
target_link_libraries(HoroRenderMetal
        PUBLIC
        HoroEngine::RenderBackendRegistry
        PRIVATE
        "-framework Foundation"
        "-framework Metal"
        "-framework QuartzCore"
        "-framework CoreGraphics"
)
