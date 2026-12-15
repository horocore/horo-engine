#include "VfxParticleVisual.h"
#include "VfxWorldCoordinates.h"
#include "VfxWorldSpawnInternal.h"

namespace Horo::Vfx {
    namespace {
        /** @brief Converts emitter-local coordinates through copied world placement without losing nearby large-world precision. */
        [[nodiscard]] Math::Vec3 Position(const VfxSpawnRequest &request, const Math::Vec3 scale, const Math::Vec3 local,
                                          const Math::WorldCoordinate64 &origin) noexcept {
            const auto rotated = request.transform.orientation.Rotate({local.x * scale.x, local.y * scale.y, local.z * scale.z});
            return {Detail::VfxRelativeAxis(request.transform.position.X(), origin.X(), rotated.x),
                    Detail::VfxRelativeAxis(request.transform.position.Y(), origin.Y(), rotated.y),
                    Detail::VfxRelativeAxis(request.transform.position.Z(), origin.Z(), rotated.z)};
        }

        [[nodiscard]] Render::VfxBatchId Batch(const Detail::VfxSpawnAsset &asset, const Detail::VfxSpawnInstance &instance) noexcept {
            return {instance.instance.scope.Value(), instance.instance.slot, instance.instance.generation, asset.emitter.slot,
                    asset.emitter.generation};
        }

        /** @brief Rejects nonfinite transformed geometry before any frame becomes immutable/published. */
        [[nodiscard]] bool ValidInstance(const Math::Vec3 position, const Math::Vec2 size, const float rotation) noexcept {
            return Math::IsFinite(position) && Math::IsFinite(size) && size.x >= 0.0F && size.y >= 0.0F && std::isfinite(rotation);
        }
    }  // namespace

    bool VfxRenderExtractor::CopySpawnParticles(const Detail::VfxSpawnAsset &asset, const Detail::VfxSpawnInstance &instance,
                                                const CpuParticleExtractView &source, Render::RenderWorldFrameData &data,
                                                const Math::WorldCoordinate64 &origin) noexcept {
        if (source.handles.size() != source.positionX.size())
            return false;
        const auto scale = instance.request.transform.scale * instance.request.scale;
        for (std::uint32_t particle = 0; particle < source.positionX.size(); ++particle) {
            const auto position = Position(instance.request, scale,
                                           {source.positionX[particle], source.positionY[particle], source.positionZ[particle]}, origin);
            const Math::Vec2 size{source.sizeX[particle] * scale.x, source.sizeY[particle] * scale.y};
            float lifetime{};
            if (!ValidInstance(position, size, source.rotation[particle]) || !Detail::SampleLifetime(asset, source, particle, lifetime))
                return false;
            data.instances_.emplace_back(source.handles[particle].particle.Value(), position, size, source.rotation[particle],
                                         source.packedColor[particle], Math::Vec3{}, asset.atlasColumns, asset.atlasRows, lifetime,
                                         asset.softDepthRange);
        }
        return true;
    }

    bool VfxRenderExtractor::AppendSpawnEmitter(Detail::VfxSpawnAsset &asset, Detail::VfxSpawnInstance &instance,
                                                Render::RenderWorldFrameData &data, const Math::WorldCoordinate64 &origin,
                                                VfxExtractionReport &report) const noexcept {
        const auto source = instance.simulation.Extract();
        if (source.HasError())
            return false;
        const auto count = static_cast<std::uint32_t>(source.Value().positionX.size());
        if (count == 0)
            return true;
        // Interleaving by depth can split every particle into its own draw run.
        const std::uint32_t draws = asset.blend == Render::VfxParticlePass::Translucent ? count
                                    : asset.blend == Render::VfxParticlePass::Additive  ? 1U
                                                                                        : 2U;
        if (report.admittedBatches == budget_.maximumBatches || count > budget_.maximumInstances - report.admittedInstances ||
            draws > budget_.maximumDrawCalls - report.reservedDrawCalls) {
            ++report.omittedBatches;
            report.omittedInstances += count;
            if (report.firstOmitted.scene == 0)
                report.firstOmitted = Batch(asset, instance);
            report.status = VfxExtractionStatus::BudgetExceeded;
            return true;
        }
        const auto first = static_cast<std::uint32_t>(data.instances_.size());
        if (!CopySpawnParticles(asset, instance, source.Value(), data, origin))
            return false;
        auto emitted = count;
        if (asset.topology == Render::VfxPrimitiveTopology::RibbonStrip) {
            emitted = Detail::BuildRibbon(std::span(data.instances_).subspan(first), asset.ribbonBreakDistance);
            data.instances_.resize(first + emitted);
            if (!emitted)
                return true;
        }
        data.batches_.emplace_back(Batch(asset, instance), asset.material, asset.mesh, asset.blend, asset.topology, false, false, first,
                                   emitted);
        ++report.admittedBatches;
        report.admittedInstances += emitted;
        report.reservedDrawCalls += asset.blend == Render::VfxParticlePass::Translucent ? emitted : draws;
        return true;
    }

    bool VfxWorld::AppendSpawnEmitters(Render::RenderWorldFrameData &data, const Math::WorldCoordinate64 &origin,
                                       VfxExtractionReport &report, VfxFlashPolicy flashes) const noexcept {
        if (!spawn_)
            return true;
        for (auto &asset : spawn_->assets) {
            if (asset.photosensitiveFlash && flashes == VfxFlashPolicy::Suppress)
                continue;
            for (auto &instance : asset.instances)
                if (instance.live && !extractor_.AppendSpawnEmitter(asset, instance, data, origin, report))
                    return false;
        }
        return true;
    }
}  // namespace Horo::Vfx
