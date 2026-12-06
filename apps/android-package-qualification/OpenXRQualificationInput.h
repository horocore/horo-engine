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

        /** @brief Attaches the authored native set and reserves its canonical source.
         * @param session Exact live unpublished native session.
         * @param getProc Official resolver for the selected instance.
         * @return Counts for the validated and attached route, or a typed refusal with native retirement retained.
         */
        [[nodiscard]] Result<OpenXRQualificationInputObservation> Prepare(const XR::OpenXRInternal::NativeSessionPreparation &session,
                                                                          PFN_xrGetInstanceProcAddr getProc);

        /** @brief Binds the prepared action and presentation space children to the issued session. */
        [[nodiscard]] Result<void> Bind(const XR::XRSessionId &session, XR::OpenXRInternal::NativeOpenXRDispatch dispatch);

        /** @brief Revokes the source and commits its neutral contribution through the actual GameActivity cutoff. */
        [[nodiscard]] Result<void> CommitNeutral(const Input::RawInputSnapshot &raw);

        /** @brief Borrows the native children for the projection-only Active session path. */
        [[nodiscard]] XR::OpenXRInternal::OpenXRActionBindings &Native() noexcept;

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
