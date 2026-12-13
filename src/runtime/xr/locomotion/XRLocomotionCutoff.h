#pragma once

/** @file XRLocomotionCutoff.h @brief Private tracking cutoff order shared by locomotion policy and Character admission. */

#include "Horo/XR/XRInteraction.h"

namespace Horo::XR::LocomotionInternal {
    /** @brief Locomotion positions and headings are consumed directly in the engine's canonical coordinates. */
    [[nodiscard]] inline bool MatchesSpace(const XRCoordinateSpace &space, const XRInteractionCutoff &tracking) noexcept {
        return space.id.IsValid() && space.id.session == tracking.session && space.worldOriginRevision == tracking.origin &&
               space.convention == XRCoordinateConvention::RightHandedYUpNegativeZForward;
    }

    /** @brief Allows repeated fixed ticks on one immutable cutoff and forward revisions in the same bound session. */
    [[nodiscard]] inline bool CurrentOrNewer(const XRInteractionCutoff &current, const XRInteractionCutoff &previous) noexcept {
        return current == previous ||
               (current.tracking > previous.tracking && current.sampledAt >= previous.sampledAt && current.origin >= previous.origin);
    }
}  // namespace Horo::XR::LocomotionInternal
