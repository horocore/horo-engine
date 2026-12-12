#pragma once

/** @file OpenXRSessionProbe.h @brief Reversible Android OpenXR session test for an installed qualification APK. */

#include "Horo/Foundation/Sha256.h"
#include "OpenXRNativeSession.h"
#include "OpenXRVulkanEnable2Binding.h"

#include <optional>

namespace Horo::AndroidQualification {
    /** @brief Binds qualification to the verified installed loader's exact digest and one development attempt. */
    [[nodiscard]] XR::XRLoaderPreflightRequest MakeOpenXRQualificationSelection(const Sha256Digest &digest);

    /** @brief Bounded observations from the successfully retired native Vulkan/OpenXR session test. */
    struct OpenXRSessionObservation final {
        std::uint32_t referenceSpaces{};
        std::uint32_t swapchainFormats{};
    };

    /** @brief Keeps independently retired Vulkan 1.3 evidence when the Vulkan 1.1 session test fails. */
    struct OpenXRSessionDiagnostic final {
        Result<OpenXRSessionObservation> session;
        std::optional<XR::OpenXRInternal::OpenXRVulkan13Observation> vulkan13;
    };

    /** @brief Keeps the verified loader, exact Activity and Vulkan binding alive until native teardown succeeds. */
    class OpenXRSessionProbe final : private XR::OpenXRInternal::IOpenXRCompositionFence {
    public:
        /** @brief Constructs one inactive probe on the GameActivity owner lane.
         * @param loader Exact verified installed loader lease.
         * @param application Retained application VM, context and Activity.
         * @param digest Verified loader digest identifying this installed profile.
         */
        OpenXRSessionProbe(std::shared_ptr<const Platform::DynamicLibrary> loader,
                           XR::OpenXRInternal::NativeOpenXRAndroidApplication application, const Sha256Digest &digest);
        /** @brief Opens, checks and retires a private Vulkan session without issuing a Play session.
         * @return Session census or typed failure, plus independent Vulkan 1.3 evidence after successful cleanup.
         * @details Retry any failed cleanup through Retire.
         */
        [[nodiscard]] OpenXRSessionDiagnostic Run();
        /** @brief Retries retirement of the exact native owner. @return Success only after its resources drain. */
        [[nodiscard]] Result<void> Retire();

    private:
        [[nodiscard]] Result<void> ValidatePreparation(const XR::XRLoaderPreflightSnapshot &snapshot,
                                                       XR::XRLoaderPreflightAttempt attempt) const override;
        [[nodiscard]] Result<void> Validate(const XR::XRSessionId &, const XR::XRLoaderPreflightSnapshot &,
                                            const XR::XRFeaturePlan &) const override;
        [[nodiscard]] Result<OpenXRSessionObservation> Probe(std::optional<XR::OpenXRInternal::OpenXRVulkan13Observation> &vulkan13);

        const XR::XRLoaderPreflightRequest selection_;
        XR::OpenXRInternal::OpenXRVulkanEnable2Binding graphics_;
        XR::OpenXRInternal::OpenXRNativeSession owner_;
    };
}  // namespace Horo::AndroidQualification
