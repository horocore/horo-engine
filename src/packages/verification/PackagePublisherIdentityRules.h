#pragma once

#include <cstddef>
#include <string_view>

namespace Horo::Packages::Detail {
    /** @brief Largest policy limit allowed for a canonical publisher identity. */
    inline constexpr std::size_t MaximumPublisherIdBytes = 255U;

    /** @brief Validates the canonical publisher grammar and the caller's byte ceiling. */
    [[nodiscard]] bool IsCanonicalPublisherIdentity(std::string_view text, std::size_t maximum) noexcept;
}  // namespace Horo::Packages::Detail
