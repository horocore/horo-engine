#include "Horo/XR/XRErrors.h"
#include "OpenXRQualificationFrame.h"

#include <limits>
#include <utility>

namespace Horo::AndroidQualification {
    using namespace XR;
    using namespace XR::OpenXRInternal;

    /** @brief Routes only the actual RuntimeHost dispatch into the qualification Input owner. */
    class OpenXRQualificationFrame::CutoffDriver final : public Runtime::RuntimeLifecycleParticipant {
    public:
        explicit CutoffDriver(OpenXRQualificationFrame &owner) noexcept : owner_(owner) {}

        Result<void> Startup(const CancellationToken &) override {
            return Result<void>::Success();
        }

        Result<void> OnPhase(Runtime::RuntimePhase phase, const Runtime::FrameContext &context) override {
            return phase == Runtime::RuntimePhase::BuildInputSnapshot ? owner_.BuildInputCutoff(context) : Result<void>::Success();
        }

        Result<void> OnFixedUpdate(const Runtime::FixedStepContext &) override {
            return Result<void>::Success();
        }

        void Shutdown() noexcept override {}

    private:
        OpenXRQualificationFrame &owner_;
    };

    /** @copydoc OpenXRQualificationFrame::StartInputHost */
    Result<void> OpenXRQualificationFrame::StartInputHost() {
        auto host = Runtime::RuntimeHost::Create(inputClock_);
        if (host.HasError())
            return Result<void>::Failure(host.ErrorValue());
        inputHost_ = std::move(host).Value();
        inputDispatch_ = inputHost_->DispatchSource();
        if (auto added = inputHost_->AddParticipant(std::make_unique<CutoffDriver>(*this)); added.HasError())
            return added;
        return inputHost_->Startup();
    }

    /** @copydoc OpenXRQualificationFrame::SampleInputTime */
    Result<XRTimeEvidence> OpenXRQualificationFrame::SampleInputTime(const Runtime::FrameContext &context) const {
        using Outcome = Result<XRTimeEvidence>;
        Runtime::RuntimeDispatchFacts facts;
        constexpr auto step = Runtime::FrameSchedulerConfig{}.fixedStep;
        const auto quantum = step.ToNanoseconds();
        if (context.dispatchEvidence.Read(inputDispatch_, Runtime::RuntimePhase::BuildInputSnapshot, facts) !=
            Runtime::RuntimeDispatchStatus::Valid)
            return Outcome::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        if ((facts.committedTick && facts.committedDuration != step) ||
            facts.committedTick > static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)() / quantum))
            return Outcome::Failure(MakeError(XRErrors::CapacityExceeded));
        const auto simulation = XRSimulationTime::Create(static_cast<std::int64_t>(facts.committedTick) * quantum);
        if (simulation.HasError())
            return Outcome::Failure(simulation.ErrorValue());
        const auto sample = SampleRuntimeTime();
        if (sample.HasError())
            return Outcome::Failure(sample.ErrorValue());
        Runtime::RuntimeDispatchFacts current;
        if (context.dispatchEvidence.Read(inputDispatch_, Runtime::RuntimePhase::BuildInputSnapshot, current) !=
                Runtime::RuntimeDispatchStatus::Valid ||
            current.frame != facts.frame || current.committedTick != facts.committedTick ||
            current.committedAttempt != facts.committedAttempt)
            return Outcome::Failure(MakeError(XRErrors::IdentityStale));
        return Outcome::Success({sample.Value(), simulation.Value(), {}});
    }

    /** @copydoc OpenXRQualificationFrame::BuildInputCutoff */
    Result<void> OpenXRQualificationFrame::BuildInputCutoff(const Runtime::FrameContext &context) {
        if (!rawCutoff_)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        const bool admitted = !inputInterrupted_ && rawCutoff_->window.focused && sessions_.Admit(session_, true).HasValue();
        return input_.CommitCutoff(*rawCutoff_, admitted ? std::optional{SampleInputTime(context)} : std::nullopt);
    }

    /** @copydoc OpenXRQualificationFrame::PumpInput */
    void OpenXRQualificationFrame::PumpInput(const Input::RawInputSnapshot &raw, bool interrupted) {
        if (rawCutoff_)
            return;
        if (!inputHost_) {
            static_cast<void>(input_.CommitCutoff(raw, std::nullopt));
            return;
        }
        rawCutoff_ = &raw;
        inputInterrupted_ = interrupted;
        const auto frame = inputHost_->RunFrame();
        rawCutoff_ = nullptr;
        if (frame.HasError()) {
            inputHost_.reset();
            inputDispatch_ = {};
            static_cast<void>(input_.CommitCutoff(raw, std::nullopt));
        }
    }

}  // namespace Horo::AndroidQualification
