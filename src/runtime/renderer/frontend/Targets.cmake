include("${PROJECT_SOURCE_DIR}/src/cmake/RenderGraphInspectionTargets.cmake")

# Non-installed same-owner topology/binding surface; implementation remains in the existing frontend.
add_library(HoroRenderGraphTemplateInterface INTERFACE)
target_include_directories(HoroRenderGraphTemplateInterface INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/graph_template/include>")
target_link_libraries(HoroRenderGraphTemplateInterface INTERFACE HoroEngine::RenderApi)

add_library(HoroRenderFrontend STATIC
        runtime/renderer/frontend/BoundedRenderQueueCore.h
        runtime/renderer/frontend/RenderTransferErrorDescriptor.h
        runtime/renderer/frontend/RenderGraphResourceLeasePool.cpp
        runtime/renderer/frontend/RenderGraphUiLease.cpp
        runtime/renderer/frontend/RenderFrameInputInternal.cpp
        runtime/renderer/frontend/RenderFrameParallelExecution.cpp
        runtime/renderer/frontend/RenderFrameGraphResources.cpp
        runtime/renderer/frontend/RenderFrameMaterialExecution.cpp
        runtime/renderer/frontend/RenderFrameGuiComposition.cpp
        runtime/renderer/frontend/RenderMultiviewResources.cpp
        runtime/renderer/frontend/RenderGraphTransientResourcePool.cpp
        runtime/renderer/frontend/RenderParallelWorkInternal.cpp
        runtime/renderer/frontend/RenderParallelWorkErrors.cpp
        runtime/renderer/frontend/RenderFrontend.cpp
        runtime/renderer/frontend/RenderFrameGraphExecution.cpp
        runtime/renderer/frontend/RenderGraphTemplatePreparation.cpp
        runtime/renderer/frontend/RenderGraphTemplateBinding.cpp
        runtime/renderer/frontend/RenderSubmissionAllocator.cpp
        runtime/renderer/frontend/RenderFrontendVfx.cpp
        runtime/renderer/frontend/RenderFrontendVfxDraws.cpp
        runtime/renderer/frontend/RenderFrontendVfxResources.cpp
        runtime/renderer/frontend/LightCullingPreparation.cpp
        runtime/renderer/frontend/ExposureGpuPreparation.cpp
        runtime/renderer/frontend/NativeReconstructionPreparation.cpp
        runtime/renderer/frontend/NativeReconstructionViewHistory.cpp
        runtime/renderer/frontend/ImageProviderRegistry.cpp
        runtime/renderer/frontend/VfxPreparation.cpp
        runtime/renderer/frontend/VfxGpuInventoryLease.cpp
        runtime/renderer/frontend/VfxGpuPreparation.cpp
        runtime/renderer/frontend/VfxGpuStorage.cpp
        runtime/renderer/frontend/VfxGpuScheduling.cpp
        runtime/renderer/frontend/VfxGpuReceipts.cpp
        runtime/renderer/frontend/VfxGpuReadback.cpp
        runtime/renderer/frontend/VfxGpuStorage.h
        runtime/renderer/frontend/VfxGpuScheduling.h
        runtime/renderer/frontend/VfxGpuReadback.h
        runtime/renderer/frontend/VfxFrontendState.h
        runtime/renderer/frontend/LightFrameBufferPool.cpp
        runtime/renderer/frontend/UiPaintFrameBufferPool.cpp
        runtime/renderer/frontend/UiPaintProgram.cpp
        runtime/renderer/frontend/UiPaintProgramEvidence.cpp
        runtime/renderer/frontend/UiPaintProgramFrames.cpp
        runtime/renderer/frontend/UiPaintProgramGeometry.cpp
        runtime/renderer/frontend/UiPaintProgramGraph.cpp
        runtime/renderer/frontend/UiPaintProgramMasks.cpp
        runtime/renderer/frontend/UiPaintProgramPaint.cpp
        runtime/renderer/frontend/UiPaintProgramRoles.cpp
        runtime/renderer/frontend/RenderFrontendInspection.cpp
        runtime/renderer/frontend/RenderFrontendResourceAccess.cpp
        runtime/renderer/frontend/RenderFrontendExternalTextures.cpp
        runtime/renderer/frontend/RenderResourceExternalImages.cpp
        runtime/renderer/frontend/RenderFrontendResourceValidation.cpp
        runtime/renderer/frontend/RenderFrontendResources.cpp
        runtime/renderer/frontend/RenderFrontendShaderResources.cpp
        runtime/renderer/frontend/RenderFrontendErrors.cpp
        runtime/renderer/frontend/RenderMemoryBudget.cpp
        runtime/renderer/frontend/RenderMemoryBudgetErrors.cpp
        runtime/renderer/frontend/RenderReadback.cpp
        runtime/renderer/frontend/RenderReadbackErrors.cpp
        runtime/renderer/frontend/RenderUpload.cpp
        runtime/renderer/frontend/RenderUploadErrors.cpp
        runtime/renderer/frontend/RenderQuery.cpp
        runtime/renderer/frontend/RenderQueryErrors.cpp
        runtime/renderer/frontend/RenderResourceOperations.cpp
        runtime/renderer/frontend/RenderResourceRegistry.cpp
        runtime/renderer/frontend/RenderResourceRegistryOperations.cpp
        runtime/renderer/frontend/RenderResourceReservationGuard.cpp
        runtime/renderer/frontend/RenderResourceSubmissionPins.cpp
        runtime/renderer/frontend/UiRenderComposition.cpp
        runtime/renderer/frontend/UiPaintComposition.cpp
        runtime/renderer/frontend/UiPaintPreparation.cpp
        runtime/renderer/frontend/UiRenderSubmission.cpp
        runtime/renderer/frontend/UiRenderSubmissionRetention.cpp
        runtime/renderer/frontend/UiRenderTextureRealization.cpp
)
add_library(HoroEngine::RenderFrontend ALIAS HoroRenderFrontend)

# Non-installed matching-backend adapter; expose only the existing typed resource access declaration.
set(_horo_frontend_access_root "${CMAKE_CURRENT_BINARY_DIR}/internal/render-frontend-access")
file(MAKE_DIRECTORY "${_horo_frontend_access_root}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/frontend/RenderFrontendResourceAccess.h"
    "${_horo_frontend_access_root}/RenderFrontendResourceAccess.h")
add_library(HoroRenderFrontendResourceAccessInternal INTERFACE)
target_include_directories(HoroRenderFrontendResourceAccessInternal INTERFACE "${_horo_frontend_access_root}")
target_link_libraries(HoroRenderFrontendResourceAccessInternal INTERFACE HoroEngine::RenderFrontend)
target_link_libraries(HoroRenderFrontend PRIVATE HoroRenderExternalImagesInterface HoroRenderGraphTemplateInterface)

target_compile_features(HoroRenderFrontend PUBLIC cxx_std_20)
target_link_libraries(HoroRenderFrontend
        PUBLIC
        HoroEngine::RenderApi
        HoroEngine::RenderBackendRegistry
        HoroEngine::RenderGraphInspection
        HoroEngine::UiPaintResources
        HoroEngine::UiGlyphResources
)
