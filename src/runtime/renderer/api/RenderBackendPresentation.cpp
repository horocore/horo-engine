#include "Horo/Runtime/Render/RenderBackend.h"

#include "Horo/Runtime/Render/FramePacingErrors.h"

namespace Horo::Render {
    /** @copydoc IRenderBackend::PollPresentationAvailability */
    Result<bool> IRenderBackend::PollPresentationAvailability(FramebufferExtent) {
        return Result<bool>::Success(true);
    }

    /** @copydoc IRenderBackend::ConfigurePresentationOutput */
    Result<RenderPresentationOutput> IRenderBackend::ConfigurePresentationOutput(const RenderPresentationOutputRequest &) {
        return Result<RenderPresentationOutput>::Failure(MakeError(RenderPresentationErrors::OutputUnsupported));
    }

    /** @copydoc IRenderBackend::PresentationOutput */
    Result<RenderPresentationOutput> IRenderBackend::PresentationOutput() const {
        return Result<RenderPresentationOutput>::Failure(MakeError(RenderPresentationErrors::OutputUnsupported));
    }

    /** @copydoc IRenderBackend::PresentWithTiming */
    Result<void> IRenderBackend::PresentWithTiming(const FrameToken frame, const PresentationTimingRequest &) {
        return Present(frame);
    }

    /** @copydoc IRenderBackend::PollNativePresentTiming */
    Result<std::optional<NativePresentTiming>> IRenderBackend::PollNativePresentTiming() {
        return Result<std::optional<NativePresentTiming>>::Failure(MakeError(FramePacingErrors::NativeTimingUnsupported));
    }
}  // namespace Horo::Render
