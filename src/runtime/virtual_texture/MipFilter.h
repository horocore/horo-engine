#pragma once

/**
 * @file MipFilter.h
 * @brief Single-level integer filtering for virtual texture cook workers.
 */

#include "Horo/VirtualTexture/PageExtraction.h"

namespace Horo::VirtualTexture::Detail {
    /** @brief Non-owning row-major source for one validated level. */
    struct Level final {
        std::span<const std::byte> bytes;
        std::uint32_t width;
        std::uint32_t height;
        std::size_t channels;

        /** @brief Derives the next nonempty level from the front of the supplied scratch buffer. */
        [[nodiscard]] Level Next(std::span<std::byte> scratch) const noexcept;
    };

    /**
     * @brief Writes the next level in scan order, allowing an in-place reduction.
     * @param level Image to reduce.
     * @param semantic Channel interpretation.
     * @param scratch Storage sized for at least one reduced image.
     * @param cancellation Stop signal polled between bounded batches.
     * @return False when cancelled.
     */
    [[nodiscard]] bool Reduce(Level level, Semantic semantic, std::span<std::byte> scratch,
                              const CancellationToken &cancellation) noexcept;
}  // namespace Horo::VirtualTexture::Detail
