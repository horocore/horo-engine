#pragma once

/** @file SceneTransactionPolicy.h @brief Shared rejection vocabulary and bounds for authored scene edits. */

#include "Horo/Foundation/ErrorCode.h"

#include <cstddef>
#include <cstdint>

namespace Horo::Editor {
    /** @brief Closed zero-mutation transaction rejection vocabulary. */
    enum class SceneTransactionFailure : std::uint8_t {
        Closed,
        WrongThread,
        Stale,
        Unauthorized,
        Cancelled,
        Invalid,
        Capacity
    };

    /** @brief Finite per-transaction limits, bounded further by the existing Scene semantic-history ceiling. */
    struct SceneTransactionLimits final {
        std::size_t maximumChanges{1024};
        std::size_t maximumPreparedBytes{32 * 1024 * 1024};
        std::size_t maximumSnapshotObjects{16'384};
    };

    /** @brief Return the stable descriptor for a rejected transaction. @param reason Closed cause. @return Descriptor. */
    [[nodiscard]] const ErrorCodeDescriptor &SceneTransactionError(SceneTransactionFailure reason) noexcept;
}  // namespace Horo::Editor
