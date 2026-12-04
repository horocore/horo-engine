#pragma once

/** @file NavigationOverlayFilter.h @brief Presentation filters for Navigation viewport evidence. */

#include "Horo/Navigation/NavigationAgentProfiles.h"
#include "Horo/Navigation/NavigationAreas.h"
#include "Horo/Navigation/NavigationIdentity.h"

#include <array>
#include <cstdint>
#include <optional>

namespace Horo::Editor {
    struct NavigationOverlayPrimitive;

    /** @brief Distinct geometry semantics with shapes that distinguish categories without color. */
    enum class NavigationOverlayKind : std::uint8_t {
        Surface,
        Walkable,
        Tile,
        Modifier,
        Link
    };

    /** @brief Classification of the evidence available for overlay drawing. */
    enum class NavigationOverlayValidity : std::uint8_t {
        Authored,
        Cooked,
        Disabled,
        Unvalidated
    };

    /** @brief Controls visibility of retained evidence during overlay presentation. */
    struct NavigationOverlayFilter final {
        std::optional<Navigation::NavigationAgentProfileId> profile;
        std::optional<Navigation::NavigationAreaId> area;
        std::optional<Navigation::SurfaceId> surface;
        std::optional<NavigationOverlayValidity> validity;
        std::array<bool, 5> kinds{true, true, true, true, true};

        /** @brief Tests exact typed identities and category visibility.
         * @param primitive Owned geometry.
         * @return True when the primitive matches the filter.
         */
        [[nodiscard]] bool Matches(const NavigationOverlayPrimitive &primitive) const noexcept;
    };
}  // namespace Horo::Editor
