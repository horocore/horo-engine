#include "Horo/Runtime/Render/MultiviewGraphWorkload.h"

#include "Horo/Runtime/Render/MaterialBinding.h"
#include "Horo/Runtime/Render/MultiviewExtractionErrors.h"
#include "Horo/Runtime/Render/MultiviewShaderParameters.h"
#include "Horo/Runtime/Render/RenderGraphWorkload.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Horo::Render {
    namespace {
        /** @brief Fixed scratch describing each exact graph resource's single semantic role in this pass. */
        class Uses final {
        public:
            explicit Uses(const CompiledRenderGraphExecution &graph) noexcept : graph_(graph) {}

            [[nodiscard]] bool Add(const RenderGraphResourceId id, const RenderGraphResourceKind kind,
                                   const RenderGraphUsageKind role) noexcept {
                if (id.owner != graph_.Owner() || id.value == 0 || id.value > graph_.Resources().size() ||
                    graph_.Resources()[id.value - 1].kind != kind)
                    return false;
                auto &entry = entries_[id.value - 1];
                if (entry.present)
                    return entry.role == role;
                entry = {true, role};
                ++count_;
                return true;
            }

            [[nodiscard]] bool Matches(const std::span<const RenderGraphResourceUsage> usages) const noexcept {
                if (usages.size() != count_)
                    return false;
                return std::ranges::all_of(usages, [this](const RenderGraphResourceUsage &use) {
                    if (use.resource.owner != graph_.Owner() || use.resource.value == 0 || use.resource.value > graph_.Resources().size())
                        return false;
                    const auto &entry = entries_[use.resource.value - 1];
                    const bool attachment =
                        entry.role == RenderGraphUsageKind::ColorAttachment || entry.role == RenderGraphUsageKind::DepthStencilAttachment;
                    return entry.present && entry.role == use.kind &&
                           use.access == (attachment ? RenderGraphAccess::Write : RenderGraphAccess::Read);
                });
            }

        private:
            struct Entry {
                bool present{};
                RenderGraphUsageKind role{};
            };

            const CompiledRenderGraphExecution &graph_;
            std::array<Entry, RenderGraphLimits::HardMaxResources> entries_{};
            std::size_t count_{};
        };

        [[nodiscard]] Result<void> Invalid() {
            return Result<void>::Failure(MakeError(MultiviewExtractionErrors::InvalidInput));
        }

        /** @brief Matches one frontend-resolved view from the graph retention request. */
        [[nodiscard]] bool HasView(const RenderGraphExecutionRequest &request, const RenderTextureViewHandle view) {
            const auto found = std::ranges::find(request.views, view, &RenderGraphTextureViewInstance::view);
            return view.IsValid() && found != request.views.end() && found->instance != 0;
        }

        /** @brief Requires one complete ordered target set with no aliased view subresources. */
        [[nodiscard]] bool AddTargets(const RenderGraphExecutionRequest &request, const RenderGraphMultiview &workload, Uses &uses) {
            const bool coverage = workload.output == MultiviewOutput::ReprojectionCoverage;
            for (std::size_t index = 0; index < workload.targets.size(); ++index) {
                const auto &target = workload.targets[index];
                if (!target.depth.IsValid() &&
                    (target.depth != RenderGraphResourceId{} || workload.output != MultiviewOutput::ProjectionColor))
                    return false;
                if (!HasView(request, target.colorView) ||
                    !uses.Add(target.color, RenderGraphResourceKind::Texture, RenderGraphUsageKind::ColorAttachment) ||
                    target.rectangle.width == 0 || target.rectangle.height == 0)
                    return false;
                if (target.depth.IsValid() &&
                    !uses.Add(target.depth, RenderGraphResourceKind::Texture, RenderGraphUsageKind::DepthStencilAttachment))
                    return false;
                if (target.depth.IsValid()) {
                    if (!HasView(request, target.depthView))
                        return false;
                } else if (target.depthView.IsValid()) {
                    return false;
                }
                if (coverage) {
                    if (target.predecessorDepth != workload.targets.front().predecessorDepth || target.predecessorDepthLayer != index ||
                        !HasView(request, target.predecessorDepthView) ||
                        !uses.Add(target.predecessorDepth, RenderGraphResourceKind::Texture, RenderGraphUsageKind::Sampled))
                        return false;
                } else if (target.predecessorDepth != RenderGraphResourceId{} || target.predecessorDepthView != RenderTextureViewHandle{} ||
                           target.predecessorDepthLayer != 0) {
                    return false;
                }
                for (const auto &prior : workload.targets.first(index))
                    if ((prior.color == target.color && prior.arrayLayer == target.arrayLayer) ||
                        (target.depth.IsValid() && prior.depth == target.depth && prior.depthArrayLayer == target.depthArrayLayer) ||
                        (coverage && prior.predecessorDepthView == target.predecessorDepthView))
                        return false;
            }
            return true;
        }

        /** @brief Selects the exact uniform ABI from the output kind and the reflected projection layout. */
        [[nodiscard]] Result<std::size_t> ParameterBytes(const MaterialBindingLayout &layout, const MultiviewOutput output,
                                                         const std::size_t viewCount) {
            if (output != MultiviewOutput::ProjectionColor)
                return MultiviewMotionParameterBytes(layout, viewCount);
            const auto normal =
                std::ranges::find(layout.parameters, MultiviewShaderParameterIds::NormalToWorld, &ShaderReflectedParameter::id);
            return normal == layout.parameters.end() ? MultiviewShaderParameterBytes(layout, viewCount)
                                                     : MultiviewEnvironmentParameterBytes(layout, viewCount);
        }

        /** @brief Matches the explicit uniform dependency to the material's actual logical buffer generation. */
        [[nodiscard]] bool ParameterBindingMatches(const CompiledRenderGraphExecution &graph, const MultiviewGraphGeometry &geometry,
                                                   const RenderGraphMultiview &workload) {
            using namespace MultiviewShaderParameterIds;
            const auto &descriptor = geometry.material->Descriptor();
            const auto viewCount = workload.targets.size();
            const auto size = ParameterBytes(descriptor.layout, workload.output, viewCount);
            const bool coverage = workload.output == MultiviewOutput::ReprojectionCoverage;
            if (descriptor.resources.size() != (coverage ? 1 + viewCount : 1) || size.HasError())
                return false;
            const auto resource = std::ranges::find(descriptor.resources, Buffer, &MaterialResourceBinding::binding);
            if (resource == descriptor.resources.end() || resource->arrayElement != 0)
                return false;
            const auto *uniform = std::get_if<MaterialBufferBinding>(&resource->value);
            const auto &binding = graph.Resources()[geometry.parameters.value - 1].binding;
            const auto *handle = std::get_if<RenderBufferHandle>(&binding);
            if (!uniform || !handle || *handle != uniform->buffer)
                return false;
            if (coverage)
                for (std::size_t eye = 0; eye < viewCount; ++eye) {
                    const auto sampled =
                        std::ranges::find(descriptor.resources, PreviousEyeDepthBindings[eye], &MaterialResourceBinding::binding);
                    const auto *view =
                        sampled == descriptor.resources.end() ? nullptr : std::get_if<RenderTextureViewHandle>(&sampled->value);
                    if (!view || sampled->arrayElement != 0 || *view != workload.targets[eye].predecessorDepthView)
                        return false;
                }
            return true;
        }

        /** @brief Resolves each visible source exactly once, preserving canonical draw order and exact resident generations. */
        [[nodiscard]] bool AddGeometry(const RenderGraphExecutionRequest &request, const RenderGraphMultiview &workload, Uses &uses) {
            using enum RenderGraphResourceKind;
            using enum RenderGraphUsageKind;
            for (std::size_t index = 0; index < workload.geometry.size(); ++index) {
                const auto &geometry = workload.geometry[index];
                if (geometry.instanceIndex != workload.scene->Draws()[index].instanceIndex || !geometry.material ||
                    !uses.Add(geometry.vertices, Buffer, VertexBuffer) || !uses.Add(geometry.indices, Buffer, IndexBuffer) ||
                    !uses.Add(geometry.parameters, Buffer, UniformBuffer))
                    return false;
                const auto &source = workload.scene->Instances()[geometry.instanceIndex];
                if (geometry.material->Id() != source.material || !ParameterBindingMatches(request.graph, geometry, workload))
                    return false;
                const auto resolved = std::ranges::find(request.meshes, source.mesh, &RenderGraphMeshInstance::mesh);
                if (resolved == request.meshes.end() || resolved->instance == 0)
                    return false;
            }
            return true;
        }
    }  // namespace

    /** @copydoc MultiviewRenderRectangle::Fits */
    bool MultiviewRenderRectangle::Fits(const FramebufferExtent allocation) const noexcept {
        return allocation.IsValid() && width != 0 && height != 0 && x <= allocation.width && y <= allocation.height &&
               width <= allocation.width - x && height <= allocation.height - y;
    }

    /** @copydoc ValidateMultiviewGraphWorkload */
    Result<void> ValidateMultiviewGraphWorkload(const RenderGraphExecutionRequest &request, const RenderGraphExecutionPass &pass,
                                                const RenderGraphMultiview &workload) {
        if (!workload.scene || pass.kind != RenderPassKind::Graphics || !workload.clearColor.IsFinite() ||
            !std::isfinite(workload.depthClear) || workload.depthClear < 0.0F || workload.depthClear > 1.0F ||
            workload.targets.size() != workload.scene->Views().size() || workload.geometry.size() != workload.scene->Draws().size() ||
            request.graph.Resources().size() > RenderGraphLimits::HardMaxResources ||
            request.meshes.size() > RenderGraphMultiview::MaximumMeshInstances ||
            request.views.size() > RenderGraphMultiview::MaximumAttachmentViews || !workload.limits.IsValid())
            return Invalid();
        if (workload.output >= MultiviewOutput::Count ||
            (workload.output != MultiviewOutput::ProjectionColor &&
             (workload.scene->Mode() != MultiviewExecutionMode::Multipass || workload.depthClear != 1.0F ||
              workload.clearColor.red != 0.0F || workload.clearColor.green != 0.0F || workload.clearColor.blue != 0.0F ||
              workload.clearColor.alpha != 0.0F)))
            return Invalid();
        if (workload.clearArea > MultiviewClearArea::AttachmentLayer)
            return Invalid();
        if (workload.output == MultiviewOutput::ReprojectionCoverage &&
            (workload.targets.size() != MultiviewShaderParameterIds::PreviousEyeDepthBindings.size() || workload.geometry.empty()))
            return Invalid();
        if (const auto live = workload.scene->Validate(workload.active); live.HasError())
            return live;
        if (!pass.usages.IsValidFor(request.graph.Usages().size()))
            return Invalid();
        if (Uses uses{request.graph}; !AddTargets(request, workload, uses) || !AddGeometry(request, workload, uses) ||
                                      !uses.Matches(request.graph.Usages().subspan(pass.usages.offset, pass.usages.count)))
            return Invalid();
        return Result<void>::Success();
    }
}  // namespace Horo::Render
