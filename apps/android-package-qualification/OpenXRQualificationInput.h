#pragma once

/** @file OpenXRQualificationInput.h @brief Qualification-only authored OpenXR action and neutral Input preparation. */

#include "Horo/XR/XRInputProjection.h"
#include "OpenXRActionBindings.h"
#include "XRTrackingPublication.h"

namespace Horo::AndroidQualification {
    /** @brief Redacted evidence produced by actual cold registration and one canonical neutral Input commit. */
    struct OpenXRQualificationInputObservation final {
        std::uint32_t scalarActions{};
        std::uint32_t poseActions{};
    };

    /** @brief Owns qualification-only native action children and their corresponding canonical Input source. */
    class OpenXRQualificationInput final : private XR::IXRBindingNeutralizer {
    public:
        /** @brief Borrows the same unpublished session through action and reference-space retirement. */
        explicit OpenXRQualificationInput(XR::OpenXRInternal::OpenXRNativeSession &session);
        /** @brief Withdraws all borrowed publication state before the enclosing Activity releases native ownership. */
        ~OpenXRQualificationInput();

        /** @brief Attaches the authored native set and reserves its canonical source.
         * @param session Exact live unpublished native session.
         * @param getProc Official resolver for the selected instance.
         * @return Counts for the validated and attached route, or a typed refusal with native retirement retained.
         */
        [[nodiscard]] Result<OpenXRQualificationInputObservation> Prepare(const XR::OpenXRInternal::NativeSessionPreparation &session,
                                                                          PFN_xrGetInstanceProcAddr getProc);

        /** @brief Binds the prepared action and presentation space children to the issued session. */
        [[nodiscard]] Result<void> Bind(const XR::XRSessionId &session, XR::XRSessionLifecycle &lifecycle, const XR::XRFeaturePlan &plan,
                                        XR::OpenXRInternal::NativeOpenXRDispatch dispatch);

        /** @brief Commits one real runtime scheduler cutoff, neutralizing withheld or refused XR input. */
        [[nodiscard]] Result<void> CommitCutoff(const Input::RawInputSnapshot &raw,
                                                const std::optional<Result<XR::XRTimeEvidence>> &eligibleTime);

        /** @brief Consumes the actual committed qualification action transitions through their own Input context. */
        [[nodiscard]] Input::ActionValue ReadCommitted(const Input::ActionId &action);

        /** @brief Latest typed native refusal from this cutoff, independent of successful neutral Input routing. */
        [[nodiscard]] const Error *SampleRefusal() const noexcept;

        /** @brief Revokes the source and commits its neutral contribution through the actual GameActivity cutoff. */
        [[nodiscard]] Result<void> CommitNeutral(const Input::RawInputSnapshot &raw);

        /** @brief Borrows the native children for the projection-only Active session path. */
        [[nodiscard]] XR::OpenXRInternal::OpenXRActionBindings &Native() noexcept;

        /** @brief Withdraws the exact source and closes native action children before their parent session. */
        [[nodiscard]] Result<void> Close();

    private:
        struct Catalog;
        /** @brief Registers the qualification catalog in its own canonical Input context. */
        [[nodiscard]] Result<Input::InputActionCollection> RegisterActions();
        /** @brief Keeps a matching registered source or leaves this cutoff neutral while changing profile. */
        [[nodiscard]] Result<bool> AdmitBinding(const Input::InputActionCollection &collection);
        /** @brief Samples and appends the current admitted source without committing Input. */
        [[nodiscard]] Result<void> Append(const XR::XRTimeEvidence &time, const Input::InputCollectionFrame &cutoff);
        void Neutralize(const XR::XRSessionId &, std::uint64_t) noexcept override;
        XR::OpenXRInternal::OpenXRNativeSession &session_;
        XR::OpenXRInternal::OpenXRActionBindings native_;
        Input::InputRouter router_;
        Input::InputContextToken context_;
        std::unique_ptr<Catalog> catalog_;
        std::array<XR::XRActiveInteractionProfile, 2> profiles_{};
        XR::XRWorldOriginRevision origin_;
        std::optional<XR::RuntimeInternal::XRTrackingPublication> tracking_;
        std::optional<XR::XRActionBindingCoordinator> bindings_;
        std::optional<XR::XRInputProjection> projection_;
        std::optional<Error> sampleRefusal_;
    };
}  // namespace Horo::AndroidQualification
