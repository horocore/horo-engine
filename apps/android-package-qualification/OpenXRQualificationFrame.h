#pragma once

/** @file OpenXRQualificationFrame.h @brief Opt-in renderer-owned stereo clear qualification. */

#include "Horo/Runtime/Render/RenderFrontend.h"
#include "OpenXRFrameCompositor.h"
#include "OpenXRPlatformTime.h"
#include "OpenXRQualificationInput.h"
#include "OpenXRSessionEvents.h"

#include <chrono>

namespace Horo::AndroidQualification {
    /** @brief Drives one real stereo clear on the same already prepared native and renderer owners. */
    class OpenXRQualificationFrame final : private XR::IXRSessionResources, private XR::OpenXRInternal::IOpenXRCompositionSpace {
    public:
        /** @brief Borrows exact owners until all frame, image, event and session work is retired. */
        OpenXRQualificationFrame(XR::OpenXRInternal::OpenXRNativeSession &native, XR::OpenXRInternal::OpenXRSwapchain &swapchain,
                                 OpenXRQualificationInput &input, Render::RenderFrontend &renderer, Render::RenderQueueId graphicsQueue,
                                 const XR::XRLoaderPreflightSnapshot &preflight, XR::OpenXRInternal::NativeOpenXRDispatch dispatch,
                                 Render::RenderTextureDescriptor texture);

        /** @brief Negotiates real projection evidence and activates the cold owners once. */
        [[nodiscard]] Result<void> Start(const XR::OpenXRInternal::NativeSystemCensus &system,
                                         const XR::OpenXRInternal::NativeSessionCensus &session);

        /** @brief Validates the retained candidate, plan and native launch attempt. */
        [[nodiscard]] Result<void> Validate(const XR::XRSessionId &, const XR::XRLoaderPreflightSnapshot &,
                                            const XR::XRFeaturePlan &) const;

        /** @brief Advances at most one frame opportunity and bounded event/retirement progress on the Activity owner lane. */
        void Pump(bool resumed);

        /** @brief True after the original frame transaction and native event protocol are done.
         * @details A terminal notification can require host-proved loss retirement before logical frame reset.
         */
        [[nodiscard]] bool Finished() const noexcept;

        /** @brief Exact result once run completed. Success requires acceptance of one two-eye projection. */
        [[nodiscard]] const Result<void> *Observation() const noexcept;

        /** @brief Progresses image and event retirement before the app destroys parent owners. */
        [[nodiscard]] Result<bool> Retire();

        /** @brief Drops old frame bookkeeping after the app has proved native session retirement. */
        [[nodiscard]] Result<void> FinishRetirement();

    private:
        [[nodiscard]] Result<void> Prepare(XR::XRSessionPreparation stage, const XR::XRSessionId &session,
                                           const XR::XRFeaturePlan &plan) override;
        void Release(XR::XRSessionPreparation, const XR::XRSessionId &) noexcept override;
        [[nodiscard]] Result<XrSpace> Borrow(const XR::XRCoordinateSpace &space) const override;
        [[nodiscard]] Result<void> OpenFrame();
        [[nodiscard]] Result<bool> ProgressFrame();
        [[nodiscard]] Result<void> Submit(const XR::XRFrameSnapshot &snapshot);
        [[nodiscard]] Result<void> FinishFrame(const XR::XRFrameId &frame);
        [[nodiscard]] Result<bool> ObserveGpu();
        void Fail(const Error &error);

        XR::OpenXRInternal::OpenXRNativeSession &native_;
        XR::OpenXRInternal::OpenXRSwapchain &swapchain_;
        OpenXRQualificationInput &input_;
        Render::RenderFrontend &renderer_;
        Render::RenderQueueId graphicsQueue_;
        XR::XRLoaderPreflightSnapshot preflight_;
        XR::OpenXRInternal::NativeOpenXRDispatch dispatch_;
        Render::RenderTextureDescriptor texture_;
        std::array<Render::FramebufferExtent, 2> recommended_{};
        std::array<Render::FramebufferExtent, 2> maximum_{};
        XR::XRSessionLifecycle sessions_{*this};
        XR::XRFrameLifecycle frames_{sessions_};
        XR::OpenXRInternal::OpenXRSessionEvents events_{native_, sessions_, frames_};
        XR::OpenXRInternal::OpenXRFrameCompositor compositor_{native_, frames_, *this};
        std::optional<XR::XRCapabilitySnapshot> capabilities_;
        std::optional<XR::OpenXRInternal::NativeFeatureProviderHandle> clock_;
        std::optional<XR::OpenXRInternal::NativeProjectionViews> views_;
        std::optional<XR::OpenXRInternal::NativeSwapchainAcquisition> image_;
        std::optional<XR::XRViewRenderPlan> plan_;
        std::optional<Render::RenderCpuWait> gpu_;
        std::optional<Result<void>> observation_;
        std::chrono::steady_clock::time_point deadline_;
        XR::XRSessionId session_;
        std::uint32_t framesWaited_{};
        bool eventBound_{};
        bool trackedImage_{};
        bool submitted_{};
        bool lost_{};
    };
}  // namespace Horo::AndroidQualification
