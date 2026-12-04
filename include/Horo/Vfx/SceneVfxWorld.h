#pragma once

/** @file SceneVfxWorld.h @brief Scene-owned VFX lifetime and immutable frame extraction. */

#include "Horo/Vfx/VfxFrame.h"
#include "Horo/Vfx/VfxIdentity.h"

#include <cstdint>

namespace Horo::Math {
    class WorldCoordinate64;
}

namespace Horo::Vfx {
    /** @brief Prepared scene-owned effects that can publish immutable output on the Scene owner lane. */
    class ISceneVfxWorld {
    public:
        virtual ~ISceneVfxWorld() = default;

        /** @brief Returns the exact incarnation that admits this world. @return Nonzero VFX Scene identity. */
        [[nodiscard]] virtual VfxIdentityScope Scene() const noexcept = 0;

        /** @brief Captures one immutable effects frame on the owning Scene lane without allocating.
         * @param frame Increasing one-based frame ordinal.
         * @param origin Captured render origin borrowed during this call.
         * @param originRevision Nonzero captured origin revision.
         * @param flashes Presentation preference for tagged output. Simulation and events continue independently.
         * @return Immutable output and typed admission or backpressure evidence.
         */
        [[nodiscard]] virtual VfxExtractionOutcome Extract(std::uint64_t frame, const Math::WorldCoordinate64 &origin,
                                                           std::uint64_t originRevision, VfxFlashPolicy flashes) noexcept = 0;
    };
}  // namespace Horo::Vfx
