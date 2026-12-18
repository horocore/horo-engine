#pragma once

/** @file RenderWorldSnapshot.h
 * @brief Immutable frame-owned CPU VFX output shared with renderer graph scheduling.
 */
#include "Horo/Math/SceneVector.h"
#include "Horo/Runtime/Render/RenderResourceIdentity.h"
#include "Horo/Runtime/Render/VfxGpuFrameValues.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Horo::Vfx {
    class VfxRenderExtractor;
}

namespace Horo::Render {
    /** @brief Maximum instances in one material-uniform draw, subject to selected-device block-size admission. */
    inline constexpr std::size_t MaximumVfxDrawInstances = 128;

    /** @brief Cooked semantic blend class; contains no recipe or backend selection. */
    enum class VfxParticlePass : std::uint8_t {
        Opaque,
        Masked,
        Translucent,
        Additive,
        Count
    };
    /** @brief Cooked geometry interpretation of packed instances. */
    enum class VfxPrimitiveTopology : std::uint8_t {
        CameraFacingBillboard,
        RibbonStrip,
        InstancedMesh,
        Count
    };

    /** @brief Stable scene/effect/emitter identity retained independently of live simulation storage. */
    struct VfxBatchId final {
        std::uint64_t scene{};
        std::uint32_t effectSlot{};
        std::uint32_t effectGeneration{};
        std::uint32_t emitterSlot{};
        std::uint32_t emitterGeneration{};
        auto operator<=>(const VfxBatchId &) const noexcept = default;
    };

    /** @brief Packed immutable render-origin-relative instance; color remains scene-linear. */
    struct VfxRenderInstance final {
        std::uint64_t particle{}; /**< Stable simulation identity, never a dense storage index. */
        Math::Vec3 position{};
        Math::Vec2 size{};
        float rotation{};
        std::uint32_t packedColor{};
        Math::Vec3 ribbonAxis{};                     /**< End minus start for a trail segment. Zero for mesh and billboard draws. */
        std::uint16_t atlasColumns{1}, atlasRows{1}; /**< Planar atlas variant only. One cell selects the original material. */
        float lifetimeFraction{};
        float softDepthRange{}; /**< Fade distance in normalized device depth units. Zero disables fading. */
    };

    /** @brief Contiguous complete-emitter slice, validated before snapshot publication. */
    struct VfxRenderBatch final {
        VfxBatchId id{};
        MaterialRuntimeId material{};
        RenderMeshHandle mesh{}; /**< Required for InstancedMesh; unused for billboard/ribbon. */
        VfxParticlePass blend{VfxParticlePass::Additive};
        VfxPrimitiveTopology topology{VfxPrimitiveTopology::CameraFacingBillboard};
        bool deferredCompatible{}; /**< Cooked material supports the selected GBuffer contract. */
        bool shadowCaster{};       /**< Only opaque/masked mesh may request the standard shadow pass. */
        std::uint32_t firstInstance{};
        std::uint32_t instanceCount{};
    };

    /** @brief Immutable GPU publication values; renderer resolves the issued receipt through its own resource registry.
     * @details No CPU particle instances, live simulator pointer or native resource lease is retained here.
     * Pending work may target a newer generation only when admitted in the same graph as its draw.
     */
    struct GpuVfxRenderBatch final {
        VfxBatchId id;
        VfxGpuPreparationReceipt preparation;
        std::uint64_t generation{};
        std::optional<GpuVfxSimulationWork> pending;
        CancellationToken lifetimeCancellation;
        Math::Vec3 originDelta;
        bool suppressDraw{}; /**< Retain pending simulation but omit this batch's graphics pass. */
    };

    /** @brief Preallocated storage; only extraction may populate an unleased slot. */
    class RenderWorldFrameData final {
    private:
        friend class Horo::Vfx::VfxRenderExtractor;
        friend class RenderWorldSnapshot;
        std::uint64_t scene_{};
        std::uint64_t frame_{};
        std::uint64_t originRevision_{};
        std::vector<VfxRenderBatch> batches_;
        std::vector<VfxRenderInstance> instances_;
        std::vector<GpuVfxRenderBatch> gpuBatches_;
    };

    /** @brief Copyable immutable lease that survives simulation, scene and extractor destruction.
     * @details Slots are reused only after all leases release. Consumers may read copies concurrently;
     * copies of one shared_ptr object itself must be externally serialized. No live-world pointer is retained.
     */
    class RenderWorldSnapshot final {
    public:
        /** @brief Returns scene incarnation or zero for an empty lease. */
        [[nodiscard]] std::uint64_t Scene() const noexcept {
            return data_ ? data_->scene_ : 0;
        }

        /** @brief Returns one-based captured frame number or zero. */
        [[nodiscard]] std::uint64_t Frame() const noexcept {
            return data_ ? data_->frame_ : 0;
        }

        /** @brief Returns captured render-origin revision or zero. */
        [[nodiscard]] std::uint64_t OriginRevision() const noexcept {
            return data_ ? data_->originRevision_ : 0;
        }

        /** @brief Returns retained complete-emitter batches. @return Immutable frame-owned slice. */
        [[nodiscard]] std::span<const VfxRenderBatch> Batches() const noexcept {
            return data_ ? std::span{data_->batches_} : std::span<const VfxRenderBatch>{};
        }

        /** @brief Returns retained packed particle data. @return Immutable frame-owned slice. */
        [[nodiscard]] std::span<const VfxRenderInstance> Instances() const noexcept {
            return data_ ? std::span{data_->instances_} : std::span<const VfxRenderInstance>{};
        }

        /** @brief Returns complete GPU batches without materializing fake CPU instances. */
        [[nodiscard]] std::span<const GpuVfxRenderBatch> GpuBatches() const noexcept {
            return data_ ? std::span{data_->gpuBatches_} : std::span<const GpuVfxRenderBatch>{};
        }

    private:
        friend class Horo::Vfx::VfxRenderExtractor;
        friend class PreparedVfxFrameSlot;
        friend class RenderFrontend;
        std::shared_ptr<const RenderWorldFrameData> data_;
    };
}  // namespace Horo::Render
