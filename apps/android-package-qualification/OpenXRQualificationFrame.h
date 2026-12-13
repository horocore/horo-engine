#pragma once

/** @file OpenXRQualificationFrame.h @brief Opt-in renderer-owned stereo clear qualification. */

#include "Horo/Runtime/Render/RenderFrontend.h"
#include "Horo/Runtime/RuntimeHost.h"
#include "OpenXRFrameCompositor.h"
#include "OpenXRPlatformTime.h"
#include "OpenXRQualificationFrameClear.h"
#include "OpenXRQualificationInput.h"
#include "OpenXRSessionEvents.h"

#include <chrono>

namespace Horo::XR::OpenXRInternal {
    class OpenXRVulkanSwapchainImages;
}

namespace Horo::AndroidQualification {
    /** @brief Redacted first refusal source for one qualification frame transaction. */
    enum class OpenXRQualificationFrameFailure : std::uint8_t {
        None,
        Start,
        ActivityPause,
        Timeout,
        Events,
        SessionLoss,
        SessionExit,
        ReferenceView,
        ReferenceLocal,
        ReferenceStage,
        Open,
        Progress,
        AttemptLimit,
        InputNeutral,
        Retirement,
        Internal,
    };

    /** @brief Drives one real stereo clear on the same already prepared native and renderer owners. */
    class OpenXRQualificationFrame final : private XR::IXRSessionResources, private XR::OpenXRInternal::IOpenXRCompositionSpace {
    public:
        /** @brief Borrows exact owners until all frame, image, event and session work is retired. */
        OpenXRQualificationFrame(XR::OpenXRInternal::OpenXRNativeSession &native, XR::OpenXRInternal::OpenXRSwapchain &swapchain,
                                 const XR::OpenXRInternal::OpenXRVulkanSwapchainImages &images, OpenXRQualificationInput &input,
                                 Render::RenderFrontend &renderer, const XR::XRLoaderPreflightSnapshot &preflight,
                                 XR::OpenXRInternal::NativeOpenXRDispatch dispatch);

        /** @brief Negotiates real projection evidence and activates the cold owners once. */
        [[nodiscard]] Result<void> Start(const XR::OpenXRInternal::NativeSystemCensus &system,
                                         const XR::OpenXRInternal::NativeSessionCensus &session);

        /** @brief Validates the retained candidate, plan and native launch attempt. */
        [[nodiscard]] Result<void> Validate(const XR::XRSessionId &, const XR::XRLoaderPreflightSnapshot &,
                                            const XR::XRFeaturePlan &) const;

        /** @brief Advances at most one frame opportunity and bounded event/retirement progress on the Activity owner lane. */
        void Pump(bool resumed, const Input::RawInputSnapshot *raw = nullptr, bool windowFocusInterrupted = false);

        /** @brief True after the original frame transaction and native event protocol are done.
         * @details A terminal notification can require host-proved loss retirement before logical frame reset.
         */
        [[nodiscard]] bool Finished() const noexcept;

        /** @brief Exact result once run completed. Success requires acceptance of one two-eye projection. */
        [[nodiscard]] const Result<void> *Observation() const noexcept;
        /** @brief Returns the first recorded failure stage. A successful attempt carries no failure stage. */
        [[nodiscard]] OpenXRQualificationFrameFailure FailurePhase() const noexcept;

        /** @brief Progresses image and event retirement before the app destroys parent owners. */
        [[nodiscard]] Result<bool> Retire();

        /** @brief Drops old frame bookkeeping after the app has proved native session retirement. */
        [[nodiscard]] Result<void> FinishRetirement();

    private:
        class CutoffDriver;
        /** @brief Publishes the projection capability revision and exact per-eye extents from the native census. */
        [[nodiscard]] Result<void> PublishCapabilities(const XR::OpenXRInternal::NativeSystemCensus &system,
                                                       const XR::OpenXRInternal::NativeSessionCensus &session);
        /** @brief Maps the currently acquired two eyes to a validated render plan before queue submission. */
        [[nodiscard]] Result<XR::XRViewRenderPlan> BuildProjectionPlan(const XR::XRFrameSnapshot &snapshot) const;
        /** @brief Samples native time and verifies the provider is still current before returning it. */
        [[nodiscard]] Result<XR::XRRuntimeTime> SampleRuntimeTime() const;
        [[nodiscard]] Result<void> Prepare(XR::XRSessionPreparation stage, const XR::XRSessionId &session,
                                           const XR::XRFeaturePlan &plan) override;
        void Release(XR::XRSessionPreparation, const XR::XRSessionId &) noexcept override;
        [[nodiscard]] Result<XrSpace> Borrow(const XR::XRCoordinateSpace &space) const override;
        [[nodiscard]] Result<void> OpenFrame();
        [[nodiscard]] Result<bool> ProgressFrame();
        [[nodiscard]] Result<void> Submit(const XR::XRFrameSnapshot &snapshot);
        [[nodiscard]] Result<void> FinishFrame(const XR::XRFrameId &frame);
        [[nodiscard]] Result<bool> ObserveGpu();
        [[nodiscard]] Result<void> StartInputHost();
        [[nodiscard]] Result<void> BuildInputCutoff(const Runtime::FrameContext &context);
        [[nodiscard]] Result<XR::XRTimeEvidence> SampleInputTime(const Runtime::FrameContext &context) const;
        void PumpInput(const Input::RawInputSnapshot &raw, bool interrupted);
        void Fail(const Error &error, OpenXRQualificationFrameFailure phase);

        XR::OpenXRInternal::OpenXRNativeSession &native_;
        XR::OpenXRInternal::OpenXRSwapchain &swapchain_;
        const XR::OpenXRInternal::OpenXRVulkanSwapchainImages &images_;
        OpenXRQualificationInput &input_;
        Render::RenderFrontend &renderer_;
        XR::XRLoaderPreflightSnapshot preflight_;
        XR::OpenXRInternal::NativeOpenXRDispatch dispatch_;
        Render::RenderTextureDescriptor texture_;
        std::array<Render::FramebufferExtent, 2> recommended_{};
        std::array<Render::FramebufferExtent, 2> maximum_{};
        XR::XRSessionLifecycle sessions_{*this};
        XR::XRFrameLifecycle frames_{sessions_};
        XR::OpenXRInternal::OpenXRSessionEvents events_{native_, sessions_, frames_};
        XR::OpenXRInternal::OpenXRFrameCompositor compositor_{native_, frames_, *this};
        SteadyClock inputClock_;
        std::unique_ptr<Runtime::RuntimeHost> inputHost_;
        Runtime::RuntimeDispatchSource inputDispatch_;
        const Input::RawInputSnapshot *rawCutoff_{};
        bool inputInterrupted_{};
        std::optional<XR::XRCapabilitySnapshot> capabilities_;
        std::optional<XR::OpenXRInternal::NativeFeatureProviderHandle> clock_;
        std::optional<XR::OpenXRInternal::NativeProjectionViews> views_;
        std::optional<XR::OpenXRInternal::NativeSwapchainAcquisition> image_;
        std::optional<XR::XRViewRenderPlan> plan_;
        std::optional<OpenXRQualificationClear> clear_;
        std::optional<Render::RenderCpuWait> gpu_;
        std::optional<Result<void>> observation_;
        OpenXRQualificationFrameFailure failurePhase_{OpenXRQualificationFrameFailure::None};
        std::chrono::steady_clock::time_point deadline_;
        XR::XRSessionId session_;
        std::uint32_t framesWaited_{};
        bool eventBound_{};
        bool trackedImage_{};
        bool submitted_{};
        bool lost_{};
    };
}  // namespace Horo::AndroidQualification
