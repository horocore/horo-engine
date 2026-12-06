#pragma once

/** @file OpenXRQualificationInput.h @brief Qualification-only authored OpenXR action and neutral Input preparation. */

#include "Horo/XR/XRInputProjection.h"
#include "OpenXRActionBindings.h"

namespace Horo::AndroidQualification {
    /** @brief Redacted evidence produced by actual cold registration and one canonical neutral Input commit. */
    struct OpenXRQualificationInputObservation final {
        std::uint32_t scalarActions{};
        std::uint32_t poseActions{};
    };

    /** @brief Owns qualification-only native action children and their corresponding canonical Input source. */
    class OpenXRQualificationInput final {
    public:
        /** @brief Borrows the same unpublished session through action and reference-space retirement. */
        explicit OpenXRQualificationInput(XR::OpenXRInternal::OpenXRNativeSession &session);

        /** @brief Attaches the authored native set, reserves its canonical source and commits a neutral GameActivity cutoff.
         * @param session Exact live unpublished native session.
         * @param getProc Official resolver for the selected instance.
         * @param raw Actual immutable cutoff from this qualification Activity's raw input collector.
         * @return Counts for the validated and attached route, or a typed refusal with native retirement retained.
         */
        [[nodiscard]] Result<OpenXRQualificationInputObservation> Prepare(const XR::OpenXRInternal::NativeSessionPreparation &session,
                                                                          PFN_xrGetInstanceProcAddr getProc,
                                                                          const Input::RawInputSnapshot &raw);

        /** @brief Withdraws the exact source and closes native action children before their parent session. */
        [[nodiscard]] Result<void> Close();

    private:
        XR::OpenXRInternal::OpenXRNativeSession &session_;
        XR::OpenXRInternal::OpenXRActionBindings native_;
        Input::InputRouter router_;
        Input::InputContextToken context_;
        std::optional<XR::XRInputProjection> projection_;
    };
}  // namespace Horo::AndroidQualification
