#pragma once

/** @file XRFeatureRequestPolicy.h
 * @brief Private feature request admission shared by project settings and runtime negotiation.
 */

#include "Horo/XR/XRFeatureNegotiation.h"

namespace Horo::XR::RuntimeInternal {
    /** @brief Validates an extra capability requirement and fallback for a known product profile.
     * @param profile Selected product profile.
     * @param feature Typed extra requirement.
     * @return True when the shape is eligible for capability negotiation.
     */
    [[nodiscard]] bool ValidExtraRequest(XRFeatureProfile profile, const XRFeatureRequest &feature) noexcept;
}  // namespace Horo::XR::RuntimeInternal
