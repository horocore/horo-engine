#include "Horo/Runtime/Render/RenderBackend.h"
#include "Horo/Runtime/Render/RenderGraphExecutionErrors.h"

namespace Horo::Render {
    /** @copydoc IRenderBackend::ParallelRecordingCapabilities */
    RenderParallelRecordingCapabilities IRenderBackend::ParallelRecordingCapabilities() const noexcept {
        return {};
    }

    /** @copydoc IRenderBackend::PrepareParallelGraph */
    Result<std::shared_ptr<IRenderParallelGraphRecording>> IRenderBackend::PrepareParallelGraph(const RenderGraphExecutionRequest &) {
        return Result<std::shared_ptr<IRenderParallelGraphRecording>>::Failure(MakeError(RenderGraphExecutionErrors::UnsupportedWorkload));
    }

    /** @copydoc IRenderBackend::AcceptParallelGraph */
    Result<void> IRenderBackend::AcceptParallelGraph(const std::shared_ptr<IRenderParallelGraphRecording> &) {
        return Result<void>::Failure(MakeError(RenderGraphExecutionErrors::UnsupportedWorkload));
    }

    /** @copydoc IRenderBackend::ObserveGraphSubmissionAcceptance */
    std::optional<bool> IRenderBackend::ObserveGraphSubmissionAcceptance(RenderTimelinePoint, std::uint64_t) const noexcept {
        return std::nullopt;
    }

    /** @copydoc IRenderBackend::ObserveSubmission */
    Result<bool> IRenderBackend::ObserveSubmission(const RenderCpuWait &) {
        return Result<bool>::Failure(MakeError(RenderGraphExecutionErrors::SubmissionObservationUnsupported));
    }

    /** @copydoc IRenderBackend::ExecuteGraph */
    Result<void> IRenderBackend::ExecuteGraph(const RenderGraphExecutionRequest &) {
        return Result<void>::Failure(MakeError(RenderGraphExecutionErrors::UnsupportedWorkload));
    }

    /** @copydoc IRenderBackend::PrepareGuiComposition */
    Result<void> IRenderBackend::PrepareGuiComposition(const GuiCompositionRequest &request) {
        if (!request.frame.IsValid() || request.mode != GuiCompositionMode::BorrowedActiveRecording || request.submission.has_value() ||
            !request.resources.empty() || !request.buffers.empty() || request.lease != nullptr)
            return Result<void>::Failure(MakeError(RenderGraphExecutionErrors::UnsupportedWorkload));
        return Result<void>::Success();
    }
}  // namespace Horo::Render
