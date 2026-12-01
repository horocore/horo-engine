#pragma once

/** @file BehaviorInstanceId.h @brief Persistent identity for one scene behavior attachment. */

#include <compare>
#include <cstdint>

namespace Horo::Gameplay {
    /** @brief Stable identity of one behavior attachment within an authored scene. */
    struct BehaviorInstanceId {
        std::uint64_t value{};

        /** @brief Reports whether this identity may be persisted. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return value != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const BehaviorInstanceId &) const noexcept = default;
    };
}  // namespace Horo::Gameplay
