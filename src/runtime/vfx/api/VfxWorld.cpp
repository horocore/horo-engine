#include "Horo/Vfx/VfxWorld.h"

#include "VfxWorldCoordinates.h"
#include "VfxWorldSpawnInternal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <new>

namespace Horo::Vfx {
    namespace {
        /** @brief Computes canonical cell differences before conversion, preserving nearby positions at large global coordinates. */
        float RelativeAxis(Math::WorldCoordinateAxis64 simulation, Math::WorldCoordinateAxis64 render, float local) noexcept {
            return Detail::VfxRelativeAxis(simulation, render, local);
        }

        /** @brief Rejects incompatible cooked material, topology and scene identities before activation. */
        bool ValidBinding(const VfxEmitterPreparation &binding, VfxIdentityScope scene) noexcept {
            using enum Render::VfxParticlePass;
            const bool solid = binding.blend == Opaque || binding.blend == Masked;
            if (!binding.atlasColumns || !binding.atlasRows || binding.atlasColumns > 256 || binding.atlasRows > 256 ||
                (binding.topology == Render::VfxPrimitiveTopology::InstancedMesh && (binding.atlasColumns > 1 || binding.atlasRows > 1)) ||
                !std::isfinite(binding.softDepthRange) || binding.softDepthRange < 0 || binding.softDepthRange > 1 ||
                (binding.softDepthRange > 0 && binding.blend != Translucent))
                return false;
            if (binding.topology == Render::VfxPrimitiveTopology::RibbonStrip &&
                (!std::isfinite(binding.ribbonBreakDistance) || binding.ribbonBreakDistance <= 0 || binding.mesh.IsValid()))
                return false;
            return binding.effect.IsValid() && binding.effect.scope == scene && binding.emitter.IsValid() &&
                   binding.emitter.scope == scene && binding.particles.buffer.IsValid() && binding.particles.buffer.scope == scene &&
                   binding.material.IsValid() && binding.blend < Count && binding.topology < Render::VfxPrimitiveTopology::Count &&
                   static_cast<unsigned>(binding.blend) == static_cast<unsigned>(binding.materialBlend) &&
                   (!solid || binding.topology == Render::VfxPrimitiveTopology::InstancedMesh) &&
                   (binding.topology != Render::VfxPrimitiveTopology::InstancedMesh || binding.mesh.IsValid()) &&
                   (!binding.shadowCaster || solid);
        }

        /** @brief Reserves maximum recipe depth/color/shadow multiplicity at extraction admission. */
        std::uint32_t DrawCost(const VfxEmitterPreparation &binding, std::uint32_t count) noexcept {
            using enum Render::VfxParticlePass;
            std::uint32_t draws = 1;
            if (binding.blend == Opaque || binding.blend == Masked)
                draws = 2;
            else if (binding.blend == Translucent)
                draws = count;
            return draws + (binding.shadowCaster ? 1U : 0U);
        }

        /** @brief Captures scene/effect/emitter generations without a pointer to live storage. */
        Render::VfxBatchId BatchId(const VfxEmitterPreparation &binding) noexcept {
            return {binding.effect.scope.Value(), binding.effect.slot, binding.effect.generation, binding.emitter.slot,
                    binding.emitter.generation};
        }

        /** @brief Compact the frame-owned sample copy in place. Dense pool indices may change after retirement.
         * Consecutive IDs form a strip. Missing samples, resets and teleports start a new strip.
         */
        std::uint32_t BuildRibbon(std::span<Render::VfxRenderInstance> samples, float breakDistance) noexcept {
            std::ranges::sort(samples, {}, &Render::VfxRenderInstance::particle);
            std::uint32_t written{};
            for (std::size_t index = 1; index < samples.size(); ++index) {
                const auto &start = samples[index - 1];
                const auto &end = samples[index];
                if (end.particle - start.particle != 1)
                    continue;
                const auto axis = end.position - start.position;
                const float length = Math::Length(axis);
                if (!std::isfinite(length) || length <= Math::DefaultEpsilon || length > breakDistance)
                    continue;
                auto segment = end;
                segment.position = start.position + axis * 0.5F;
                segment.ribbonAxis = axis;
                segment.size.y = length;
                samples[written++] = segment;
            }
            return written;
        }

        /** @brief Keeps overload evidence bounded while accumulating every omitted complete batch. */
        void Omit(VfxExtractionReport &report, const VfxEmitterPreparation &binding, std::uint32_t count) noexcept {
            if (report.omittedBatches == 0)
                report.firstOmitted = BatchId(binding);
            ++report.omittedBatches;
            report.omittedInstances += count;
            report.status = VfxExtractionStatus::BudgetExceeded;
        }
    }  // namespace

    namespace {
        bool ValidExtractionBounds(VfxExtractionBudget budget, std::uint32_t gpuBatchCapacity) noexcept {
            constexpr std::uint32_t MaxBatches = 4'096;
            if (constexpr std::uint32_t MaxFrameSlots = 16; gpuBatchCapacity > budget.maximumBatches || budget.maximumBatches == 0 ||
                                                            budget.maximumBatches > MaxBatches || budget.maximumInstances == 0 ||
                                                            budget.maximumInstances > CpuParticleBufferHardLimits::Particles ||
                                                            budget.maximumDrawCalls == 0 || budget.maximumDrawCalls > MaxBatches * 3U ||
                                                            budget.frameSlots == 0 || budget.frameSlots > MaxFrameSlots)
                return false;
            return true;
        }
    }  // namespace

    /** @copydoc VfxRenderExtractor::Prepare */
    Result<VfxRenderExtractor> VfxRenderExtractor::Prepare(const VfxExtractionBudget budget, std::uint32_t gpuBatchCapacity) {
        if (!ValidExtractionBounds(budget, gpuBatchCapacity))
            return Result<VfxRenderExtractor>::Failure(MakeError(VfxErrors::LimitExceeded));
        if (const auto bytes =
                static_cast<std::uint64_t>(budget.frameSlots) *
                (static_cast<std::uint64_t>(budget.maximumBatches) * sizeof(Render::VfxRenderBatch) +
                 static_cast<std::uint64_t>(budget.maximumInstances) * sizeof(Render::VfxRenderInstance) +
                 static_cast<std::uint64_t>(gpuBatchCapacity) * sizeof(Render::GpuVfxRenderBatch) + sizeof(Render::RenderWorldFrameData));
            bytes > budget.maximumBytes || budget.maximumBytes > CpuParticleBufferHardLimits::Bytes)
            return Result<VfxRenderExtractor>::Failure(MakeError(VfxErrors::LimitExceeded));
        try {
            VfxRenderExtractor extractor;
            extractor.budget_ = budget;
            extractor.owner_ = std::this_thread::get_id();
            extractor.slots_.reserve(budget.frameSlots);
            for (std::uint32_t slot = 0; slot < budget.frameSlots; ++slot) {
                auto frame = std::make_shared<Render::RenderWorldFrameData>();
                frame->batches_.reserve(budget.maximumBatches);
                frame->instances_.reserve(budget.maximumInstances);
                frame->gpuBatches_.reserve(gpuBatchCapacity);
                if (const auto actualBytes =
                        static_cast<std::uint64_t>(budget.frameSlots) *
                        (frame->batches_.capacity() * sizeof(Render::VfxRenderBatch) +
                         frame->instances_.capacity() * sizeof(Render::VfxRenderInstance) +
                         frame->gpuBatches_.capacity() * sizeof(Render::GpuVfxRenderBatch) + sizeof(Render::RenderWorldFrameData));
                    actualBytes > budget.maximumBytes)
                    return Result<VfxRenderExtractor>::Failure(MakeError(VfxErrors::LimitExceeded));
                extractor.slots_.push_back(std::move(frame));
            }
            return Result<VfxRenderExtractor>::Success(std::move(extractor));
        } catch (const std::bad_alloc &) {
            return Result<VfxRenderExtractor>::Failure(MakeError(VfxErrors::ParticleBufferAllocationFailed));
        }
    }

    /** @copydoc VfxWorld::VfxWorld */
    VfxWorld::VfxWorld(VfxIdentityScope scene, VfxRenderExtractor extractor)
        : scene_(scene), extractor_(std::move(extractor)), owner_(std::this_thread::get_id()) {}

    Result<void> VfxWorld::ValidateCpuBindings(VfxIdentityScope scene, std::span<const VfxEmitterPreparation> bindings) {
        for (std::size_t index = 0; index < bindings.size(); ++index) {
            if (!ValidBinding(bindings[index], scene))
                return Result<void>::Failure(MakeError(VfxErrors::ParticleModeIncompatible));
            for (std::size_t previous = 0; previous < index; ++previous) {
                const auto &left = bindings[previous];
                const auto &right = bindings[index];
                if (left.emitter.slot == right.emitter.slot || left.particles.buffer.slot == right.particles.buffer.slot ||
                    (left.effect.slot == right.effect.slot && left.effect != right.effect))
                    return Result<void>::Failure(MakeError(VfxErrors::IdentityInvalid));
            }
        }
        return Result<void>::Success();
    }

    Result<void> VfxWorld::PrepareCpuEmitters(std::span<const VfxEmitterPreparation> bindings) {
        emitters_.reserve(bindings.size());
        for (const auto &binding : bindings) {
            auto buffer = CpuParticleBuffer::Create(binding.particles);
            if (buffer.HasError())
                return Result<void>::Failure(buffer.ErrorValue());
            emitters_.emplace_back(binding, std::move(buffer).Value(), false);
        }
        return Result<void>::Success();
    }

    /** @copydoc VfxWorld::Prepare */
    Result<std::unique_ptr<VfxWorld>> VfxWorld::Prepare(VfxIdentityScope scene, std::span<const VfxEmitterPreparation> cpu,
                                                        VfxExtractionBudget budget) {
        return Prepare(scene, cpu, {}, budget);
    }

    /** @copydoc VfxWorld::Play */
    Result<void> VfxWorld::Play(EffectSystemId effect) {
        if (owner_ != std::this_thread::get_id())
            return Result<void>::Failure(MakeError(VfxErrors::ParticleBufferThreadViolation));
        if (shutDown_)
            return Result<void>::Failure(MakeError(VfxErrors::ParticleBufferShutDown));
        bool found = false;
        if (!CanPlayGpu(effect, found))
            return Result<void>::Failure(MakeError(VfxErrors::IdentityInvalid));
        if (auto ready = CheckCpuPlay(effect, found); ready.HasError())
            return ready;
        if (!found)
            return Result<void>::Failure(MakeError(VfxErrors::IdentityInvalid));
        for (auto &emitter : emitters_)
            if (emitter.binding.effect == effect)
                emitter.live = true;
        SetGpuLive(effect);
        return Result<void>::Success();
    }

    /** @copydoc VfxWorld::Stop */
    Result<EffectSystemId> VfxWorld::Stop(EffectSystemId effect) {
        if (owner_ != std::this_thread::get_id())
            return Result<EffectSystemId>::Failure(MakeError(VfxErrors::ParticleBufferThreadViolation));
        if (shutDown_)
            return Result<EffectSystemId>::Failure(MakeError(VfxErrors::IdentityInvalid));
        if (!HasLiveEffect(effect))
            return Result<EffectSystemId>::Failure(MakeError(VfxErrors::IdentityInvalid));
        auto next = effect;
        const bool exhausted = effect.generation == std::numeric_limits<std::uint32_t>::max();
        if (!exhausted)
            ++next.generation;
        for (auto &emitter : emitters_) {
            if (emitter.binding.effect == effect) {
                if (auto cleared = emitter.particles.Clear(); cleared.HasError())
                    return Result<EffectSystemId>::Failure(cleared.ErrorValue());
                emitter.live = false;
                emitter.retired = exhausted;
                emitter.binding.effect = next;
            }
        }
        StopGpu(effect, next, exhausted);
        if (exhausted)
            return Result<EffectSystemId>::Failure(MakeError(VfxErrors::GenerationExhausted));
        return Result<EffectSystemId>::Success(next);
    }

    /** @copydoc VfxWorld::Particles */
    Result<CpuParticleBuffer *> VfxWorld::Particles(EffectSystemId effect, EmitterId emitter) {
        if (owner_ != std::this_thread::get_id())
            return Result<CpuParticleBuffer *>::Failure(MakeError(VfxErrors::ParticleBufferThreadViolation));
        for (auto &entry : emitters_)
            if (!shutDown_ && entry.live && entry.binding.effect == effect && entry.binding.emitter == emitter)
                return Result<CpuParticleBuffer *>::Success(&entry.particles);
        return Result<CpuParticleBuffer *>::Failure(MakeError(VfxErrors::IdentityInvalid));
    }

    /** @copydoc VfxWorld::Extract */
    VfxExtractionOutcome VfxWorld::Extract(std::uint64_t frame, const Math::WorldCoordinate64 &origin, std::uint64_t revision,
                                           VfxFlashPolicy flashes) noexcept {
        return extractor_.Extract(*this, frame, origin, revision, flashes);
    }

    /** @copydoc VfxWorld::Shutdown */
    Result<void> VfxWorld::Shutdown() {
        if (owner_ != std::this_thread::get_id())
            return Result<void>::Failure(MakeError(VfxErrors::ParticleBufferThreadViolation));
        for (auto &emitter : emitters_) {
            if (auto closed = emitter.particles.Shutdown(); closed.HasError())
                return closed;
            emitter.live = false;
        }
        ShutdownGpu();
        ShutdownSpawns();
        shutDown_ = true;
        return Result<void>::Success();
    }

    /** @copydoc VfxRenderExtractor::CopyParticles */
    bool VfxRenderExtractor::CopyParticles(const VfxEmitterPreparation &binding, const CpuParticleBuffer &particles,
                                           const CpuParticleSoAConstView &source, Render::RenderWorldFrameData &data,
                                           const Math::WorldCoordinate64 &origin) noexcept {
        const auto count = static_cast<std::uint32_t>(source.positionX.size());
        for (std::uint32_t particle = 0; particle < count; ++particle) {
            const Math::Vec3 position{source.positionX[particle], source.positionY[particle], source.positionZ[particle]};
            const auto &simulationOrigin = binding.simulationOrigin;
            const Math::Vec3 relative{RelativeAxis(simulationOrigin.X(), origin.X(), position.x),
                                      RelativeAxis(simulationOrigin.Y(), origin.Y(), position.y),
                                      RelativeAxis(simulationOrigin.Z(), origin.Z(), position.z)};
            if (!Math::IsFinite(relative) || !std::isfinite(source.sizeX[particle]) || !std::isfinite(source.sizeY[particle]) ||
                source.sizeX[particle] < 0 || source.sizeY[particle] < 0 || !std::isfinite(source.rotation[particle])) {
                return false;
            }
            CpuParticleHandle identity;
            if (particles.TryHandleAt(particle, identity) != CpuParticleReadStatus::Complete) {
                return false;
            }
            float lifetime{};
            if (binding.atlasColumns > 1 || binding.atlasRows > 1) {
                const auto age = source.age[particle];
                const auto limit = source.maximumAge[particle];
                if (!std::isfinite(age) || !std::isfinite(limit) || age < 0 || limit <= 0)
                    return false;
                lifetime = std::min(age, limit) / limit;
            }
            data.instances_.emplace_back(identity.particle.Value(), relative, Math::Vec2{source.sizeX[particle], source.sizeY[particle]},
                                         source.rotation[particle], source.packedColor[particle], Math::Vec3{}, binding.atlasColumns,
                                         binding.atlasRows, lifetime, binding.softDepthRange);
        }
        return true;
    }

    /** @copydoc VfxRenderExtractor::AppendEmitter */
    bool VfxRenderExtractor::AppendEmitter(const VfxEmitterPreparation &binding, const CpuParticleBuffer &particles,
                                           Render::RenderWorldFrameData &data, const Math::WorldCoordinate64 &origin,
                                           VfxExtractionReport &report) const noexcept {
        CpuParticleSoAConstView source;
        if (particles.TryReadView(source) != CpuParticleReadStatus::Complete) {
            report.status = VfxExtractionStatus::InvalidParticleData;
            return false;
        }
        const auto count = static_cast<std::uint32_t>(source.positionX.size());
        if (count == 0)
            return true;
        const auto draws = DrawCost(binding, count);
        if (report.admittedBatches == budget_.maximumBatches || count > budget_.maximumInstances - report.admittedInstances ||
            draws > budget_.maximumDrawCalls - report.reservedDrawCalls) {
            Omit(report, binding, count);
            return true;
        }
        const auto first = static_cast<std::uint32_t>(data.instances_.size());
        if (!CopyParticles(binding, particles, source, data, origin)) {
            report.status = VfxExtractionStatus::InvalidParticleData;
            return false;
        }
        auto emitted = count;
        if (binding.topology == Render::VfxPrimitiveTopology::RibbonStrip) {
            emitted = BuildRibbon(std::span(data.instances_).subspan(first), binding.ribbonBreakDistance);
            data.instances_.resize(first + emitted);
            if (!emitted)
                return true;
        }
        data.batches_.emplace_back(BatchId(binding), binding.material, binding.mesh, binding.blend, binding.topology,
                                   binding.deferredCompatible, binding.shadowCaster, first, emitted);
        ++report.admittedBatches;
        report.admittedInstances += emitted;
        report.reservedDrawCalls += DrawCost(binding, emitted);
        return true;
    }

    bool VfxWorld::AppendCpuEmitters(Render::RenderWorldFrameData &data, const Math::WorldCoordinate64 &origin, VfxExtractionReport &report,
                                     VfxFlashPolicy flashes) const noexcept {
        for (const auto &emitter : emitters_) {
            if (emitter.binding.photosensitiveFlash && flashes == VfxFlashPolicy::Suppress)
                continue;
            if (emitter.live && !extractor_.AppendEmitter(emitter.binding, emitter.particles, data, origin, report))
                return false;
        }
        return AppendSpawnEmitters(data, origin, report, flashes);
    }

    /** @copydoc VfxRenderExtractor::Extract */
    VfxExtractionOutcome VfxRenderExtractor::Extract(const VfxWorld &world, std::uint64_t frame, const Math::WorldCoordinate64 &origin,
                                                     std::uint64_t revision, VfxFlashPolicy flashes) noexcept {
        VfxExtractionOutcome outcome;
        auto &report = outcome.report;
        if (owner_ != std::this_thread::get_id() || world.owner_ != owner_) {
            report.status = VfxExtractionStatus::ThreadViolation;
            return outcome;
        }
        if (world.shutDown_) {
            report.status = VfxExtractionStatus::ShutDown;
            return outcome;
        }
        if (frame == 0 || frame <= lastFrame_ || revision == 0) {
            report.status = VfxExtractionStatus::InvalidFrame;
            return outcome;
        }
        const auto available = std::ranges::find_if(slots_, [](const auto &slot) {
            return slot.use_count() == 1;
        });
        if (available == slots_.end()) {
            report.status = VfxExtractionStatus::FramesRetained;
            return outcome;
        }
        auto &data = **available;
        data.batches_.clear();
        data.instances_.clear();
        data.gpuBatches_.clear();
        data.scene_ = world.scene_.Value();
        data.frame_ = frame;
        data.originRevision_ = revision;
        // Require explicit permission for tagged flashes across fixed, spawned and GPU emitters.
        const auto policy = flashes == VfxFlashPolicy::Present ? VfxFlashPolicy::Present : VfxFlashPolicy::Suppress;
        if (!world.AppendCpuEmitters(data, origin, report, policy) || !AppendGpuEmitters(world, data, origin, report, policy))
            return outcome;
        lastFrame_ = frame;
        outcome.snapshot.data_ = *available;
        return outcome;
    }
}  // namespace Horo::Vfx
