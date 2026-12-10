#pragma once

/** @file QueryResultCacheLimits.h @brief Admission limits for retained query results. */

#include "Horo/Foundation/Result.h"

#include <cstddef>
#include <cstdint>

namespace Horo::AI {
    /** @brief Project budget for completed adaptive results retained by one Scene. */
    struct QueryResultCacheLimits final {
        static constexpr std::size_t HardEntries = 256;
        static constexpr std::size_t HardBytes = 128 * 1024 * 1024;

        std::size_t maximumEntries{};
        std::size_t maximumBytes{};
        std::uint64_t lifetimeTicks{};

        [[nodiscard]] constexpr bool WithinHardLimits() const noexcept {
            return maximumEntries > 0 && maximumEntries <= HardEntries && maximumBytes > 0 && maximumBytes <= HardBytes &&
                   lifetimeTicks > 0;
        }

        /** @brief Validates the actual minimum metadata budget for adaptive retention without a Scene.
         * @return Success when the limits can reserve one cache slot's metadata, or a typed limit failure.
         */
        [[nodiscard]] Result<void> ValidateRetentionLimits() const;
    };
}  // namespace Horo::AI
