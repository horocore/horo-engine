#pragma once

/**
 * @file SceneObjectId.h
 * @brief Stable object identity for authored scene documents.
 */

#include <compare>
#include <cstdint>

namespace Horo::SceneSource {
    /** @brief Stable identity of an authored scene object within one document session. */
    struct SceneObjectId {
        std::uint64_t value{0};

        /** @brief Reports whether this ID can identify an object. @return Whether the ID is nonzero. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return value != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const SceneObjectId &) const noexcept = default;
    };
}  // namespace Horo::SceneSource
