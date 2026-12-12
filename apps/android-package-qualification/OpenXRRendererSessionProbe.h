#pragma once

/** @file OpenXRRendererSessionProbe.h @brief Reversible renderer-owned Android OpenXR session qualification. */

#include "Horo/Runtime/Render/RenderFrontend.h"

#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
#include "OpenXRQualificationInput.h"
#endif
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
#include "OpenXRQualificationFrame.h"
#endif

namespace Horo::Input {
    struct RawInputSnapshot;
}

#include "OpenXRNativeCensus.h"
#include "OpenXRRendererVulkanBinding.h"
#include "OpenXRSessionProbe.h"
#include "OpenXRVulkanSwapchain.h"

namespace Horo::AndroidQualification {
    /** @brief Census and exact application API of one renderer-owned OpenXR session. */
    struct OpenXRRendererSessionObservation final {
        OpenXRSessionObservation census;
        Render::VulkanApiVersion api;
        XR::OpenXRInternal::NativeDisplayRates displayRates;
    };

    /** @brief Exact dimensions and format of an ordinary stereo color allocation after complete native teardown. */
    struct OpenXRProjectionTargetObservation final {
        Render::FramebufferExtent extent;
        Render::RenderTextureFormat format;
        std::uint32_t viewCount{};
        std::uint32_t imageCount{};
    };

#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
    /** @brief Keeps the original failure and its redacted stage together until native retirement. */
    struct OpenXRQualificationFrameObservation final {
        Result<void> result;
        OpenXRQualificationFrameFailure failurePhase{OpenXRQualificationFrameFailure::None};
    };
#endif

    /** @brief Owns an unpublished session using the canonical Vulkan renderer without a window surface. */
    class OpenXRRendererSessionProbe final : private XR::OpenXRInternal::IOpenXRCompositionFence {
    public:
        /** @brief Retains the verified loader and Activity for one owner-lane attempt. */
        OpenXRRendererSessionProbe(std::shared_ptr<const Platform::DynamicLibrary> loader,
                                   XR::OpenXRInternal::NativeOpenXRAndroidApplication application, const Sha256Digest &digest);

        /** @brief Initializes the real Vulkan backend and reads the unpublished session census exactly once. */
        void Run(const Input::RawInputSnapshot &raw);

        /** @brief Polls exact retirement debt, from the session to the backend and discovery instance.
         * @return True only after retirement is proven, false for pending GPU work, or the original retirement error for retry.
         */
        [[nodiscard]] Result<bool> Retire();

        /** @brief Supplies the one census when all native owners have retired. */
        [[nodiscard]] const Result<OpenXRRendererSessionObservation> *CompletedObservation() const noexcept;
        /** @brief Supplies independent projection target preparation or refusal evidence after native retirement. */
        [[nodiscard]] const Result<OpenXRProjectionTargetObservation> *CompletedProjectionTarget() const noexcept;
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
        /** @brief Supplies the independent cold action and neutral commit result once its native children are retired. */
        [[nodiscard]] const Result<OpenXRQualificationInputObservation> *CompletedInput() const noexcept;
#endif
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        /** @brief Advances the opt-in frame while the exact Activity is live and reports when retirement may proceed. */
        [[nodiscard]] bool PumpFrame(bool resumed, const Input::RawInputSnapshot &raw, bool windowFocusInterrupted);
        /** @brief Supplies the actual stereo projection outcome after complete retirement. */
        [[nodiscard]] const OpenXRQualificationFrameObservation *CompletedFrame() const noexcept;
#endif

    private:
        /** @brief Prepares the selected runtime, exact Vulkan device and unpublished native census. */
        [[nodiscard]] Result<OpenXRRendererSessionObservation> Probe(const Input::RawInputSnapshot &raw);

        /** @brief Discovery evidence retained for the exact renderer-owned session preparation. */
        struct PreparedRendererSession final {
            XR::XRLoaderPreflightSnapshot preflight;
            PFN_xrGetInstanceProcAddr resolver;
        };

        /** @brief Prepares discovery and initializes the runtime-selected Vulkan renderer. */
        [[nodiscard]] Result<PreparedRendererSession> PrepareRendererSession();
        /** @brief Releases native frame, input and swapchain children before their parent session. */
        [[nodiscard]] Result<bool> RetireSessionTree();
        /** @brief Registers and initializes the existing Vulkan graph backend without WSI. */
        [[nodiscard]] Result<void> InitializeRenderer();
        /** @brief Creates a real cold target and prepares the borrowed Vulkan color views on the selected renderer. */
        [[nodiscard]] Result<OpenXRProjectionTargetObservation> PrepareProjectionTarget(
            const XR::OpenXRInternal::NativeSessionPreparation &session, const XR::OpenXRInternal::NativeSessionCensus &census,
            PFN_xrGetInstanceProcAddr getProc);
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
        /** @brief Runs the optional authored Input preparation without replacing the session census. */
        void PrepareInput(const XR::OpenXRInternal::NativeSessionPreparation &preparation,
                          const XR::OpenXRInternal::NativeSessionCensus &facts, PFN_xrGetInstanceProcAddr resolver,
                          const Input::RawInputSnapshot &raw);
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        /** @brief Starts the bounded frame attempt after both projection and Input preparation succeeded. */
        void StartFrame(const XR::OpenXRInternal::NativeSessionPreparation &preparation,
                        const XR::OpenXRInternal::NativeSessionCensus &facts, PFN_xrGetInstanceProcAddr resolver);
        /** @brief Keeps the original error with its qualifying failure stage until cleanup completes. */
        void FailFrame(const Error &error, OpenXRQualificationFrameFailure phase);
#endif
        /** @brief Commits the exact neutral cutoff or retains its original action/Input refusal. */
        void CompleteInput(const Input::RawInputSnapshot &raw);
#endif
        [[nodiscard]] Result<void> ValidatePreparation(const XR::XRLoaderPreflightSnapshot &snapshot,
                                                       XR::XRLoaderPreflightAttempt attempt) const override;
        [[nodiscard]] Result<void> Validate(const XR::XRSessionId &, const XR::XRLoaderPreflightSnapshot &,
                                            const XR::XRFeaturePlan &) const override;

        /** @brief Native swapchain dies before the translator and its matching renderer reference. */
        struct ProjectionTarget final {
            ProjectionTarget(Render::RenderFrontend &renderer, XR::OpenXRInternal::OpenXRRendererVulkanBinding &binding,
                             XR::OpenXRInternal::OpenXRNativeSession &native, const XrGraphicsBindingVulkan2KHR &graphics,
                             Render::Detail::VulkanExternalViewDispatch views);

            XR::OpenXRInternal::OpenXRVulkanSwapchainImages images;
            XR::OpenXRInternal::OpenXRSwapchain owner;
        };

        const XR::XRLoaderPreflightRequest selection_;
        Render::Detail::VulkanEditorGraphicsBridge graphics_;
        XR::OpenXRInternal::OpenXRRendererVulkanBinding binding_;
        XR::OpenXRInternal::OpenXRNativeSession native_;
        Render::RenderBackendRegistry registry_;
        std::unique_ptr<Render::RenderFrontend> renderer_;
        std::optional<ProjectionTarget> projection_;
        std::optional<Result<OpenXRRendererSessionObservation>> observation_;
        std::optional<Result<OpenXRProjectionTargetObservation>> projectionObservation_;
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
        std::optional<OpenXRQualificationInput> input_;
        std::optional<Result<OpenXRQualificationInputObservation>> inputObservation_;
        bool neutralCommitted_{};
#endif
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        std::optional<OpenXRQualificationFrame> frame_;
        std::optional<OpenXRQualificationFrameObservation> frameObservation_;
#endif
        bool retireSession_{};
        bool retired_{};
    };
}  // namespace Horo::AndroidQualification
