#pragma once

/** @file OperationTypes.h @brief User-facing operation lifecycle and category values. */

#include <cstdint>

namespace Horo {
    /** @brief User-facing operation lifecycle. */
    enum class OperationState : std::uint8_t {
        Queued,
        Running,
        Waiting,
        Cancelling,
        Succeeded,
        Failed,
        Cancelled,
    };

    /** @brief Stable coarse operation category used by presentation filters. */
    enum class OperationKind : std::uint8_t {
        Build,
        Cook,
        Import,
        Index,
        Validation,
        Other,
    };
}  // namespace Horo
