#include "OpenXRPlatformTime.h"

#include "Horo/XR/XRErrors.h"

#include <bit>
#include <format>

#if defined(_WIN32)
#include <windows.h>
#ifndef XR_USE_PLATFORM_WIN32
#define XR_USE_PLATFORM_WIN32
#endif
#else
#include <time.h>
#ifndef XR_USE_TIMESPEC
#define XR_USE_TIMESPEC
#endif
#endif
#if defined(XR_USE_GRAPHICS_API_VULKAN)
#include <vulkan/vulkan.h>
#endif
#include <openxr/openxr_platform.h>

namespace Horo::XR::OpenXRInternal {
    /** @copydoc SampleOpenXRPlatformTime */
    Result<XRRuntimeTime> SampleOpenXRPlatformTime(XrInstance instance, PFN_xrVoidFunction convert) {
        using Outcome = Result<XRRuntimeTime>;
        if (instance == XR_NULL_HANDLE || !convert)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
#if defined(_WIN32)
        using NativeCounterConversion = PFN_xrConvertWin32PerformanceCounterToTimeKHR;
        LARGE_INTEGER counter{};
        if (!QueryPerformanceCounter(&counter))
#else
        using NativeCounterConversion = PFN_xrConvertTimespecTimeToTimeKHR;
        timespec counter{};
        // The extension requires the native CLOCK_MONOTONIC epoch.
        if (clock_gettime(CLOCK_MONOTONIC, &counter) != 0)
#endif
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        XrTime sample{};
        if (const auto result = std::bit_cast<NativeCounterConversion>(convert)(instance, &counter, &sample); result != XR_SUCCESS)
            return Outcome::Failure(
                MakeError(XRErrors::OperationUnavailable, std::format("{} failed (XrResult {})", OpenXRPlatformTimeRoute().extensionSymbol,
                                                                      static_cast<std::int32_t>(result))));
        return XRRuntimeTime::Create(sample);
    }
}  // namespace Horo::XR::OpenXRInternal
