#pragma once

/** @file XRLocomotionCutoff.h @brief Private tracking cutoff order shared by locomotion policy and Character admission. */

#include "Horo/XR/XRInteraction.h"

namespace Horo::XR::LocomotionInternal {
    /** @brief Allows repeated fixed ticks on one immutable cutoff and forward revisions in the same bound session. */
    [[nodiscard]] inline bool CurrentOrNewer(const XRInteractionCutoff &current, const XRInteractionCutoff &previous) noexcept {
        return current == previous ||
               (current.tracking > previous.tracking && current.sampledAt >= previous.sampledAt && current.origin >= previous.origin);
    }
}  // namespace Horo::XR::LocomotionInternal
