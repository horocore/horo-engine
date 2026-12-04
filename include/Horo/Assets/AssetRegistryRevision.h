#pragma once

/** @file AssetRegistryRevision.h @brief Process-local asset registry publication identity. */

#include <compare>
#include <cstdint>

namespace Horo::Assets {
    /** @brief Monotonic process-local revision of one published registry snapshot. */
    struct AssetRegistryRevision {
        std::uint64_t value{};
        [[nodiscard]] constexpr auto operator<=>(const AssetRegistryRevision &) const noexcept = default;
    };
}  // namespace Horo::Assets
