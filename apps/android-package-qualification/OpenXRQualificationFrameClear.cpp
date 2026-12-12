#include "OpenXRQualificationFrameClear.h"

#include "Horo/XR/XRErrors.h"
#include "RenderExternalImages.h"

#include <array>
#include <utility>

namespace Horo::AndroidQualification {
    using namespace Render;

    namespace {
        constexpr std::uint32_t StereoViews{2};
    }  // namespace

    /** @copydoc OpenXRQualificationClear::OpenXRQualificationClear */
    OpenXRQualificationClear::OpenXRQualificationClear(RenderFrontend &renderer, FramebufferExtent extent, RenderGraphResourceId slot,
                                                       RenderGraphPassRef pass, Detail::PreparedRenderGraphTemplate topology,
                                                       std::uint64_t deviceIncarnation) noexcept
        : renderer_(&renderer), extent_(extent), slot_(slot), pass_(pass), topology_(std::move(topology)),
          deviceIncarnation_(deviceIncarnation) {}

    /** @copydoc OpenXRQualificationClear::Prepare */
    Result<OpenXRQualificationClear> OpenXRQualificationClear::Prepare(RenderFrontend &renderer,
                                                                       const Detail::RenderExternalTextureFacts &color) {
        using Outcome = Result<OpenXRQualificationClear>;
        if (color.descriptor.layerCount != StereoViews || color.deviceIncarnation != renderer.Capabilities().support.deviceIncarnation)
            return Outcome::Failure(MakeError(XR::XRErrors::ExternalTargetInvalid));
        auto created = RenderGraphBuilder::Create({.maxPasses = 1, .maxResources = 1, .maxUsages = 1, .maxDependencies = 1});
        if (created.HasError())
            return Outcome::Failure(created.ErrorValue());
        auto builder = std::move(created).Value();
        const auto pass = builder.AddPass(RenderPassKind::Graphics, RenderQueueRole::Graphics);
        if (pass.HasError())
            return Outcome::Failure(pass.ErrorValue());
        const auto slot = Detail::PreparedRenderGraphTemplate::DeclareTexture(builder, color.descriptor, color.acquired,
                                                                              color.requiredFinal, color.deviceIncarnation);
        if (slot.HasError())
            return Outcome::Failure(slot.ErrorValue());
        const auto target = slot.Value().resource;
        if (const auto added = builder.AddUsage({pass.Value(), target, RenderGraphAccess::Write, RenderGraphUsageKind::ColorAttachment});
            added.HasError())
            return Outcome::Failure(added.ErrorValue());
        auto graph = builder.Finalize();
        if (graph.HasError())
            return Outcome::Failure(graph.ErrorValue());
        const std::array queues{RenderQueueAssignment{RenderQueueRole::Graphics, color.acquired.queue}};
        const std::array slots{slot.Value()};
        auto topology = Detail::PreparedRenderGraphTemplate::Prepare(std::move(graph).Value(), slots, {}, queues, 1);
        if (topology.HasError())
            return Outcome::Failure(topology.ErrorValue());
        return Outcome::Success(
            {renderer, color.descriptor.extent, target, pass.Value(), std::move(topology).Value(), color.deviceIncarnation});
    }

    /** @copydoc OpenXRQualificationClear::Submit */
    Result<RenderCpuWait> OpenXRQualificationClear::Submit(std::uint64_t frame, RenderTextureHandle texture) {
        using Outcome = Result<RenderCpuWait>;
        const std::array bindings{Detail::RenderGraphExternalTextureBinding{slot_, texture}};
        const auto graph = topology_.Bind(*renderer_, 0, bindings);
        if (graph.HasError())
            return Outcome::Failure(graph.ErrorValue());
        auto opened = renderer_->BeginFrame({frame, extent_});
        if (opened.HasError())
            return Outcome::Failure(opened.ErrorValue());
        auto rendererFrame = std::move(opened).Value();
        auto reserved = rendererFrame.ReserveSubmission(RenderQueueRole::Graphics);
        if (reserved.HasError())
            return Outcome::Failure(reserved.ErrorValue());
        const std::array workload{RenderGraphPassWorkload{pass_, RenderGraphColorAttachment{slot_, {}}}};
        const std::array submission{RenderGraphQueueSubmission{reserved.Value(), {0, 1}}};
        const auto cleared = rendererFrame.ExecuteSubmittedGraph(*graph.Value(), workload, submission);
        if (cleared.HasError())
            return Outcome::Failure(cleared.ErrorValue());
        const auto submitted = rendererFrame.Present();
        if (submitted.HasError())
            return Outcome::Failure(submitted.ErrorValue());
        return Outcome::Success({.completion = reserved.Value().signal, .expectedDeviceIncarnation = deviceIncarnation_});
    }

}  // namespace Horo::AndroidQualification
