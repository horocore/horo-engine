#pragma once

/** @file VfxSpawnPreparation.h
 * @brief Cold CPU effect recipes and scene-wide spawn and extraction reservations.
 */

#include "Horo/Runtime/Render/StandardPbrMaterial.h"
#include "Horo/Vfx/CpuParticleSimulator.h"
#include "Horo/Vfx/EffectInstancePool.h"
#include "Horo/Vfx/ParticleSystemDescriptor.h"
#include "Horo/Vfx/VfxSpawnRequest.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace Horo::Vfx {
    /** @brief Explicit finite cold reservation, shared by all prepared recipes rather than multiplied per asset. */
    struct VfxSpawnBudget final {
        std::uint32_t maximumPending{64};
        std::uint32_t maximumResults{64};
        std::uint32_t maximumOwners{16};
        std::uint32_t maximumProducers{16};
        std::uint32_t maximumInstances{64};
        std::uint32_t maximumParticles{16'384};
        std::uint64_t maximumBytes{64U * 1024U * 1024U};
        float maximumDeltaSeconds{1.0F};
    };

    /** @brief Aggregate host-ledger reservation, shared across all effects in one scene.
     * @details Draw credits reserve the worst permitted depth/color/shadow multiplicity per batch.
     * The host subtracts ordinary scene draws before assigning this slice. No independent per-effect allowance exists.
     */
    struct VfxExtractionBudget final {
        std::uint32_t maximumBatches{};
        std::uint32_t maximumInstances{};
        std::uint32_t maximumDrawCalls{};
        std::uint32_t frameSlots{};
        std::size_t maximumBytes{};                                /**< Includes all prepared immutable frame payload copies. */
        ParticleCookTier materialTier{ParticleCookTier::Standard}; /**< Host-selected visual profile for CPU particle draws. */

        /** @brief Compact keeps authored opacity without sampling scene depth.
         * @param range Validated material fade range. @return Effective range stored in the prepared recipe.
         */
        [[nodiscard]] constexpr float ResolveSoftDepthRange(float range) const noexcept {
            return materialTier == ParticleCookTier::Compact ? 0.0F : range;
        }
    };

    /** @brief Scalar schema entry copied from the genuine prepared CPU GameplayInput declaration. */
    struct VfxSpawnParameter final {
        std::uint16_t channel{};
        float minimum{};
        float maximum{};
    };

    /** @brief One asset's finite prepared CPU recipe; no graph compilation or native GPU resource admission is implied.
     * @details The canonical simulator copies all supported kernel inputs during preparation. Collision adapters and arbitrary
     * stage callbacks are unsupported here; renderer material/mesh handles remain host-admitted values, not native admission evidence.
     * Mesh placement requires identity spawn orientation and effective Z scale one; translation/XY scale and particle-local Z rotation
     * retain the existing renderer representation. Unsupported placement is rejected before queue/dedup mutation.
     */
    struct VfxSpawnAssetPreparation final {
        Assets::AssetId asset;
        std::shared_ptr<const ParticleSystemDescriptor> particles;
        CpuParticleSimulatorCreateInfo simulation;
        std::uint32_t maximumInstances{1};
        std::uint32_t requiredReserve{};
        std::uint32_t initialBurst{1};
        float durationSeconds{1.0F}; /**< Explicit effect lifetime, after which all particles retire; no unbounded tail. */
        std::uint64_t parameterSchema{};
        Render::MaterialRuntimeId material;
        Render::MaterialAlphaMode materialBlend{Render::MaterialAlphaMode::Additive};
        Render::RenderMeshHandle mesh{};             /**< Host-admitted geometry for Mesh output; empty for planar draws. */
        float ribbonBreakDistance{10.0F};            /**< World-space discontinuity threshold for trail samples. */
        std::uint16_t atlasColumns{1}, atlasRows{1}; /**< Planar material grid in row-major order. */
        float softDepthRange{};                      /**< Translucent fade range in projected depth units. */
    };

    /** @brief Immutable copied recipe availability; sufficient for cold mapping validation without exposing storage. */
    struct VfxSpawnAssetInfo final {
        Assets::AssetId asset;
        std::uint64_t parameterSchema{};
        std::array<VfxSpawnParameter, VfxSpawnHardLimits::Parameters> parameters{};
        std::uint32_t parameterCount{};
        std::uint32_t maximumInstances{};
        std::uint32_t requiredReserve{};
        bool requiredGameplay{};
    };

    /** @brief Bounded owner phase report; detailed correlated outcomes remain in the result prefix. */
    struct VfxSpawnUpdate final {
        VfxSpawnStatus status{VfxSpawnStatus::Empty};
        std::uint32_t consumed{};
        std::uint32_t live{};
        std::uint32_t retired{};
        VfxSpawnOutcome firstFailure;
    };
}  // namespace Horo::Vfx
