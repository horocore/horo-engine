#pragma once

/** @file PCGPreviewSnapshot.h @brief Immutable presentation state of an Editor PCG preview. */

#include "Horo/Foundation/ErrorCode.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace Horo::Editor {
    struct PCGPreviewOverlay;

    /** @brief Owner-visible preview lifecycle. */
    enum class PCGPreviewPhase : std::uint8_t {
        Idle,
        Evaluating,
        Ready,
        Failed,
        Cancelled,
        Closed
    };

    /** @brief Bounded owner-thread projection safe for presentation without a session pointer. */
    struct PCGPreviewSnapshot final {
        PCGPreviewPhase phase{PCGPreviewPhase::Idle};
        std::uint64_t request{};
        std::shared_ptr<const PCGPreviewOverlay> overlay;
        std::optional<Error> error;
        bool reusedPlan{}; /**< True only for a published overlay evaluated from the session's last verified plan. */
    };
}  // namespace Horo::Editor
