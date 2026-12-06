#pragma once

/** @file OpenXRRendererSessionProbe.h @brief Reversible renderer-owned Android OpenXR session qualification. */

#include "OpenXRRendererVulkanBinding.h"
#include "OpenXRSessionProbe.h"

namespace Horo::AndroidQualification {
    /** @brief Owns an unpublished session using the canonical Vulkan renderer without a window surface. */
    class OpenXRRendererSessionProbe final : private XR::OpenXRInternal::IOpenXRCompositionFence {
    public:
        /** @brief Retains the verified loader and Activity for one owner-lane attempt. */
        OpenXRRendererSessionProbe(std::shared_ptr<const Platform::DynamicLibrary> loader,
                                   XR::OpenXRInternal::NativeOpenXRAndroidApplication application, const Sha256Digest &digest);

        /** @brief Initializes the real Vulkan backend and reads the unpublished session census exactly once. */
        void Run();

        /** @brief Polls exact retirement debt, from the session to the backend and discovery instance.
         * @return True only after retirement is proven, false for pending GPU work, or the original retirement error for retry.
         */
        [[nodiscard]] Result<bool> Retire();

        /** @brief Supplies the one census when all native owners have retired. */
        [[nodiscard]] const Result<OpenXRSessionObservation> *CompletedObservation() const noexcept;

    private:
        /** @brief Prepares the selected runtime, exact Vulkan device and unpublished native census. */
        [[nodiscard]] Result<OpenXRSessionObservation> Probe();
        /** @brief Registers and initializes the existing Vulkan graph backend without WSI. */
        [[nodiscard]] Result<void> InitializeRenderer();
        [[nodiscard]] Result<void> ValidatePreparation(const XR::XRLoaderPreflightSnapshot &snapshot,
                                                       XR::XRLoaderPreflightAttempt attempt) const override;
        [[nodiscard]] Result<void> Validate(const XR::XRSessionId &, const XR::XRLoaderPreflightSnapshot &,
                                            const XR::XRFeaturePlan &) const override;

        const XR::XRLoaderPreflightRequest selection_;
        Render::Detail::VulkanEditorGraphicsBridge graphics_;
        XR::OpenXRInternal::OpenXRRendererVulkanBinding binding_;
        XR::OpenXRInternal::OpenXRNativeSession native_;
        Render::RenderBackendRegistry registry_;
        std::unique_ptr<Render::IRenderBackend> renderer_;
        std::optional<Result<OpenXRSessionObservation>> observation_;
        bool retireSession_{};
        bool retired_{};
    };
}  // namespace Horo::AndroidQualification
