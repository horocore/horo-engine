#pragma once

/**
 * @file PrimitiveId.h
 * @brief Stable serialized identities for built-in scene primitives.
 */

#include <compare>
#include <string_view>

namespace Horo::Runtime {
    /** @brief Stable serialized identity of a built-in scene primitive. */
    struct PrimitiveId {
        std::string_view value;

        /** @brief Reports whether the identity contains a non-empty stable token. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return !value.empty();
        }

        [[nodiscard]] constexpr auto operator<=>(const PrimitiveId &) const noexcept = default;
    };
}  // namespace Horo::Runtime
