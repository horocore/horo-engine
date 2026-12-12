#pragma once

/** @file EnvironmentQueryPointBounds.h @brief Reservation bounds for captured native EQS point generators. */

#include <cstddef>

namespace Horo::AI {
    struct BuiltinPointQueryCandidates;

    namespace Detail::PointQuery {
        /** @brief Returns the authored upper bound or the pinned live provider's capacity. */
        [[nodiscard]] std::size_t CandidateLimit(const BuiltinPointQueryCandidates &candidates) noexcept;
    }  // namespace Detail::PointQuery
}  // namespace Horo::AI
