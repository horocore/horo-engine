#pragma once

/** @file OpenXRDiagnosticHost.h
 * @brief Explicit Activity-owned cold OpenXR diagnostic for the signed qualification APK.
 */

#include <cstdint>
#include <memory>

struct android_app;

namespace Horo::Input {
    struct RawInputSnapshot;
}

namespace Horo::XR::OpenXRInternal {
    class AndroidOpenXRColdDiscovery;
}

namespace Horo::AndroidQualification {
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_SESSION)
    class OpenXRSessionProbe;
#endif
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION)
    class OpenXRRendererSessionProbe;
#endif

    /** @brief Queues one diagnostic per Activity and consumes it after pending lifecycle commands. */
    class OpenXRDiagnosticHost final {
    public:
        /** @brief Begins one Activity diagnostic with no native ownership. */
        OpenXRDiagnosticHost() noexcept;
        /** @brief Releases private storage after the host has polled retained native ownership. */
        ~OpenXRDiagnosticHost();
        OpenXRDiagnosticHost(const OpenXRDiagnosticHost &) = delete;
        OpenXRDiagnosticHost &operator=(const OpenXRDiagnosticHost &) = delete;

        /** @brief Observes a GameActivity lifecycle command on the application's native lane.
         * @param command Exact native callback command received by the app owner.
         */
        void Command(std::int32_t command) noexcept;

        /** @brief Runs the queued diagnostic only while the same Activity is resumed and live.
         * @param app GameActivity running this host and its JNI lifetime.
         */
        void Pump(android_app &app, const Input::RawInputSnapshot &raw) noexcept;

        /** @brief Retries retained native destruction on the Activity lane.
         * @return True after successful native retirement or when there is no ownership debt.
         * @details Retirement can progress after pause, stop or destroy. A renderer-owned census is reported once after retirement.
         */
        [[nodiscard]] bool PollRetirement() noexcept;

    private:
        /** @brief Records one diagnostic outcome and retains its exact native owner on retirement failure. */
        void Probe(android_app &app, const Input::RawInputSnapshot &raw);

        enum class State {
            Waiting,
            Queued,
            Attempted
        };
        State state_{State::Waiting};
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        bool resumed_{};
        bool inputFocusInterrupted_{};
#endif
        std::unique_ptr<XR::OpenXRInternal::AndroidOpenXRColdDiscovery> discovery_;
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_SESSION)
        std::unique_ptr<OpenXRSessionProbe> session_;
#endif
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION)
        std::unique_ptr<OpenXRRendererSessionProbe> rendererSession_;
#endif
    };
}  // namespace Horo::AndroidQualification
