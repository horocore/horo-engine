#pragma once

/** @file EditorViewportRevision.h @brief Editor-session viewport revision identity. */

#include <compare>
#include <cstdint>

namespace Horo::Editor {
    /** @brief Monotonic viewport-state revision within one editor session. */
    struct ViewportRevision {
        std::uint64_t value{0};

        [[nodiscard]] constexpr auto operator<=>(const ViewportRevision &) const noexcept = default;
    };
}  // namespace Horo::Editor
