#pragma once

/** @file PhysicsDensityLimits.h @brief Shared density limits for canonical Physics authoring. */

namespace Horo::Physics {
    /** @brief CanonicalV1 minimum density in kg/m³. */
    inline constexpr float MinimumPhysicsDensity = 0.001F;
    /** @brief CanonicalV1 maximum density in kg/m³. */
    inline constexpr float MaximumPhysicsDensity = 1.0e7F;
}  // namespace Horo::Physics
