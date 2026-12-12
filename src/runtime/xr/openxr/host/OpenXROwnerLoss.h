#pragma once

/** @file OpenXROwnerLoss.h
 * @brief Definitive native owner loss shared by frame and image dispatch.
 */

#include <cstdint>
#include <openxr/openxr.h>

namespace Horo::XR::OpenXRInternal {
    /** @brief The exact owner withdrawn by a definitive native dispatch failure. */
    enum class NativeOwnerLoss : std::uint8_t {
        None,
        Session,
        Instance
    };

    /** @brief Distinguishes definitive loss from recoverable errors and successful pending-loss codes. */
    [[nodiscard]] constexpr NativeOwnerLoss ClassifyOwnerLoss(const XrResult result) noexcept {
        if (result == XR_ERROR_INSTANCE_LOST)
            return NativeOwnerLoss::Instance;
        return result == XR_ERROR_SESSION_LOST ? NativeOwnerLoss::Session : NativeOwnerLoss::None;
    }
}  // namespace Horo::XR::OpenXRInternal
