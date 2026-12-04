#pragma once

/** @file LightComponent.h @brief Backend-neutral authored light values. */

#include "Horo/Math/SceneVector.h"

#include <compare>
#include <cstdint>

namespace Horo::Runtime {
    /** @brief Core light kinds available without a package. */
    enum class LightKind : std::uint8_t {
        Directional,
        Point,
        Spot,
    };

    /** @brief Backend-neutral authored light values. */
    struct LightComponent {
        LightKind kind{LightKind::Directional};
        Math::Vec3 color{1.0F, 1.0F, 1.0F};
        float intensity{1.0F};
        float range{10.0F};
        float innerConeRadians{0.3490659F};
        float outerConeRadians{0.7853982F};
        bool enabled{true}; /**< Whether runtime lighting behavior is active. */

        [[nodiscard]] constexpr auto operator<=>(const LightComponent &) const noexcept = default;
    };
}  // namespace Horo::Runtime
