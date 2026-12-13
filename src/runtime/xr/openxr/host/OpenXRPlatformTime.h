#pragma once

/** @file OpenXRPlatformTime.h @brief Official platform counter conversion for selected native OpenXR hosts. */

#include "Horo/XR/XRSpacePose.h"
#include "OpenXRNativeSession.h"

namespace Horo::XR::OpenXRInternal {
    /** @brief Returns the official conversion extension and symbol for the host's monotonic clock. */
    [[nodiscard]] constexpr NativeFeatureProviderRoute OpenXRPlatformTimeRoute() noexcept {
#if defined(_WIN32)
        return {"XR_KHR_win32_convert_performance_counter_time", "xrConvertWin32PerformanceCounterToTimeKHR"};
#else
        return {"XR_KHR_convert_timespec_time", "xrConvertTimespecTimeToTimeKHR"};
#endif
    }

    /** @brief Converts a real platform monotonic observation using the exact current OpenXR instance and admitted dispatch.
     * @param instance Native instance that admitted the verified platform time route.
     * @param convert Function borrowed synchronously for that instance.
     * @return Actual native XR runtime time or typed counter/conversion failure.
     */
    [[nodiscard]] Result<XRRuntimeTime> SampleOpenXRPlatformTime(XrInstance instance, PFN_xrVoidFunction convert);
}  // namespace Horo::XR::OpenXRInternal
