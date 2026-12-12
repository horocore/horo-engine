#pragma once

/**
 * @file PageStorage.h
 * @brief Disjoint staging checks shared by extraction and encoding.
 */

#include <cstddef>
#include <functional>
#include <span>

namespace Horo::VirtualTexture::Detail {
    /** @brief Avoids relational comparisons between pointers to unrelated allocations. */
    [[nodiscard]] inline bool Overlaps(std::span<const std::byte> left, std::span<const std::byte> right) noexcept {
        const std::less<const std::byte *> before;
        return !left.empty() && !right.empty() && before(left.data(), right.data() + right.size()) &&
               before(right.data(), left.data() + left.size());
    }
}  // namespace Horo::VirtualTexture::Detail
