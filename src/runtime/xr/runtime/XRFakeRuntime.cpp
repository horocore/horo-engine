#include "Horo/XR/XRFakeRuntime.h"

#include "Horo/XR/XRSessionErrors.h"
#include "host/XRFakeRuntimeHostComposition.h"

#include <algorithm>
#include <cmath>
#include <new>

namespace Horo::XR {
    namespace {
        /** @brief Check finite, canonical scalar/vector values without interpreting Input semantics. */
        [[nodiscard]] bool ValidActionValue(const XRFakeAction &action) noexcept {
            if (!std::isfinite(action.value[0]) || !std::isfinite(action.value[1]))
                return false;
            if (!action.active && action.value != std::array<float, 2>{})
                return false;
            if (action.kind != XRFakeActionKind::Vector2 && action.value[1] != 0)
                return false;
            return action.kind != XRFakeActionKind::Boolean || action.value[0] == 0 || action.value[0] == 1;
        }
    }  // namespace

    /** @copydoc XRFakeRuntime::Resources::Prepare */
    Result<void> XRFakeRuntime::Resources::Prepare(const XRSessionPreparation stage, const XRSessionId &candidate,
                                                   const XRFeaturePlan &plan) {
        if (failStage == stage)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (!composition)
            return Result<void>::Success();
        try {
            auto result = composition->Prepare(stage, candidate, plan);
            if (result.HasError())
                composition->Release(stage, candidate);
            return result;
        } catch (...) {
            composition->Release(stage, candidate);
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        }
    }

    /** @copydoc XRFakeRuntime::Resources::Release */
    void XRFakeRuntime::Resources::Release(const XRSessionPreparation stage, const XRSessionId &session) noexcept {
        if (composition)
            composition->Release(stage, session);
    }

    /** @copydoc XRFakeRuntime::XRFakeRuntime */
    XRFakeRuntime::XRFakeRuntime() noexcept : sessions_(resources_), frames_(sessions_) {}

    /** @copydoc XRFakeRuntime::~XRFakeRuntime */
    XRFakeRuntime::~XRFakeRuntime() {
        Shutdown();
    }

    /** @copydoc XRFakeRuntime::Activate */
    Result<XRSessionId> XRFakeRuntime::Activate(const XRCapabilitySnapshot &capabilities, const XRFeaturePlan &plan,
                                                const XRFrameLimits limits, const std::optional<XRSessionPreparation> failStage) {
        if (!sessions_.IsOwnerThread())
            return Result<XRSessionId>::Failure(MakeError(XRSessionErrors::WrongThread));
        if (shutdown_)
            return Result<XRSessionId>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (failStage && *failStage >= XRSessionPreparation::Count)
            return Result<XRSessionId>::Failure(MakeError(XRErrors::OperationInvalid));
        if (!ValidActivationLimits(capabilities, plan, limits))
            return Result<XRSessionId>::Failure(MakeError(XRErrors::CapacityExceeded));
        if (plan.Profile() == XRFeatureProfile::FoveatedInsetProjection && limits.maximumViews != plan.Limits().maximumViews)
            return Result<XRSessionId>::Failure(MakeError(XRErrors::OperationInvalid));
        if (plan.Decision(XRCapability::SpaceWarp).state == XRFeatureDecisionState::OptionalEnabled)
            return Result<XRSessionId>::Failure(MakeError(XRErrors::OperationUnsupported, "Fake XR has no SpaceWarp provider."));
        if (plan.Decision(XRCapability::CancellableHaptics).state == XRFeatureDecisionState::Required)
            return Result<XRSessionId>::Failure(MakeError(XRErrors::OperationUnsupported, "Fake XR has no cancellable haptic output."));
        resources_.failStage = failStage;

        struct ResetStage final {
            Resources &resources;

            explicit ResetStage(Resources &value) noexcept : resources(value) {}

            ResetStage(const ResetStage &) = delete;
            ResetStage &operator=(const ResetStage &) = delete;

            ~ResetStage() {
                resources.failStage.reset();
            }
        };

        ResetStage reset{resources_};

        // Resource callbacks may reuse the caller's capability and plan variables for the next activation.
        const auto evidence = capabilities;
        auto activated = sessions_.Activate(evidence, evidence.System(), evidence.Revision(), plan);
        resources_.failStage.reset();
        if (!activated.HasValue())
            return activated;
        frames_.ResetAfterQuiescence();
        const XRViewConfigurationId configuration{activated.Value(), {.index = 1, .generation = 1}};
        const auto bound = frames_.BindConfiguration(configuration, evidence, limits);
        HORO_INVARIANT(bound == XRFrameStatus::Ok);
        limits_ = limits;
        plan_ = sessions_.AcceptedPlan();
        script_.clear();
        cursor_ = 0;
        timeline_ = {};
        return activated;
    }

    bool XRFakeRuntime::ValidActivationLimits(const XRCapabilitySnapshot &capabilities, const XRFeaturePlan &plan,
                                              const XRFrameLimits limits) noexcept {
        return limits.maximumViews <= capabilities.Limits().maximumViews && limits.maximumViews <= plan.Limits().maximumViews &&
               limits.maximumViews <= XRFrameHardLimits::MaximumViews && limits.maximumImages <= XRFrameHardLimits::MaximumImages &&
               limits.maximumLayers <= XRFrameHardLimits::MaximumLayers;
    }

    /** @copydoc XRFakeRuntime::ValidateStep */
    XRFrameStatus XRFakeRuntime::ValidateStep(const XRFakeStep &step, const XRSessionId &session) const {
        using enum XRFakeFailure;
        if ((step.event && *step.event > XRSessionEvent::Ready) || step.failure >= Count)
            return XRFrameStatus::InvalidInput;
        if (!step.executeFrame && (!step.event || step.actionCount != 0 || step.viewCount != 0 || step.failure != None))
            return XRFrameStatus::InvalidInput;
        if (!RuntimeInternal::SupportsXRFakeFrameFailure(step.failure, step.shouldRender))
            return XRFrameStatus::Unsupported;
        if (step.executeFrame && !step.prediction.IsValid())
            return XRFrameStatus::InvalidInput;
        if (step.viewCount > limits_.maximumViews || step.actionCount > XRFakeLimits::MaximumActions ||
            step.actionCount > plan_->Limits().maximumActions)
            return XRFrameStatus::CapacityExceeded;
        if (step.shouldRender && step.executeFrame && (step.viewCount == 0 || limits_.maximumImages == 0 || limits_.maximumLayers == 0))
            return XRFrameStatus::Unsupported;
        const auto views = ValidateViews(step, session);
        return views == XRFrameStatus::Ok ? ValidateActions(step, session) : views;
    }

    /** @copydoc XRFakeRuntime::ValidateViews */
    XRFrameStatus XRFakeRuntime::ValidateViews(const XRFakeStep &step, const XRSessionId &session) const noexcept {
        if (step.executeFrame && step.shouldRender && plan_->Profile() == XRFeatureProfile::FoveatedInsetProjection &&
            step.viewCount != limits_.maximumViews)
            return XRFrameStatus::InvalidInput;
        for (std::size_t i = 0; i < step.views.size(); ++i) {
            if (i >= step.viewCount) {
                if (step.views[i])
                    return XRFrameStatus::InvalidInput;
                continue;
            }
            if (!step.views[i])
                return XRFrameStatus::InvalidInput;
            const auto &pose = *step.views[i];
            if (pose.Session() != session)
                return XRFrameStatus::StaleSession;
            if (pose.Purpose() != XRPosePurpose::PresentationPrediction || pose.Time().renderPrediction != step.prediction)
                return XRFrameStatus::InvalidInput;
        }
        return XRFrameStatus::Ok;
    }

    /** @copydoc XRFakeRuntime::ValidateActions */
    XRFrameStatus XRFakeRuntime::ValidateActions(const XRFakeStep &step, const XRSessionId &session) const noexcept {
        if (step.actionCount != 0 && !step.actionSampleTime.IsValid())
            return XRFrameStatus::InvalidInput;
        for (std::uint32_t i = 0; i < step.actionCount; ++i) {
            const auto &action = step.actions[i];
            if (!action.action.IsValid() || action.kind >= XRFakeActionKind::Count || !ValidActionValue(action))
                return XRFrameStatus::InvalidInput;
            if (action.action.session != session)
                return XRFrameStatus::StaleSession;
            constexpr std::array capabilities{XRCapability::BooleanActions, XRCapability::FloatActions, XRCapability::Vector2Actions};
            if (const auto decision = plan_->Decision(capabilities[static_cast<std::size_t>(action.kind)]).state;
                decision != XRFeatureDecisionState::Required && decision != XRFeatureDecisionState::OptionalEnabled)
                return XRFrameStatus::Unsupported;
            if (std::any_of(step.actions.begin(), step.actions.begin() + i, [&action](const XRFakeAction &prior) {
                return prior.action.slot.index == action.action.slot.index;
            }))
                return XRFrameStatus::Duplicate;
        }
        return XRFrameStatus::Ok;
    }

    /** @copydoc XRFakeRuntime::Timeline::Accepts */
    bool XRFakeRuntime::Timeline::Accepts(const XRFakeStep &step) const noexcept {
        if (!step.executeFrame)
            return true;
        return (!prediction.IsValid() || step.prediction > prediction) &&
               (!step.actionSampleTime.IsValid() || !sample.IsValid() || step.actionSampleTime >= sample);
    }

    /** @copydoc XRFakeRuntime::Timeline::Record */
    void XRFakeRuntime::Timeline::Record(const XRFakeStep &step) noexcept {
        if (!step.executeFrame)
            return;
        prediction = step.prediction;
        if (step.actionSampleTime.IsValid())
            sample = step.actionSampleTime;
    }

    /** @copydoc XRFakeRuntime::LoadScript */
    XRFrameStatus XRFakeRuntime::LoadScript(const XRSessionId &session, const std::span<const XRFakeStep> steps) {
        if (!sessions_.IsOwnerThread())
            return XRFrameStatus::WrongThread;
        if (shutdown_)
            return XRFrameStatus::Shutdown;
        if (!session.IsValid())
            return XRFrameStatus::InvalidInput;
        if (session != sessions_.ownedSession_ || sessions_.Snapshot().state == XRSessionState::Lost)
            return XRFrameStatus::StaleSession;
        if (steps.size() > XRFakeLimits::MaximumSteps)
            return XRFrameStatus::CapacityExceeded;
        auto preview = timeline_;
        for (const auto &step : steps) {
            if (const auto status = ValidateStep(step, session); status != XRFrameStatus::Ok)
                return status;
            if (!preview.Accepts(step))
                return XRFrameStatus::InvalidInput;
            preview.Record(step);
        }
        try {
            std::vector<XRFakeStep> copied(steps.begin(), steps.end());
            script_.swap(copied);
        } catch (const std::bad_alloc &) {
            return XRFrameStatus::CapacityExceeded;
        }
        cursor_ = 0;
        return XRFrameStatus::Ok;
    }

    /** @copydoc XRFakeRuntime::RunFrame */
    XRFrameStatus XRFakeRuntime::RunFrame(const XRFakeStep &step, const XRSessionId &session, XRFakeOutcome &outcome) noexcept {
        using enum XRFakeFailure;
        if (const auto reserved = frames_.ReserveWait(session); reserved.status != XRFrameStatus::Ok)
            return reserved.status;
        outcome.failure = step.failure;
        if (step.failure == Wait) {
            static_cast<void>(frames_.CancelWait());
            return XRFrameStatus::Unavailable;
        }
        const auto waited = frames_.RecordWait(step.prediction, step.shouldRender);
        // Begin failures recover through an explicit fake begin retry before zero-layer completion.
        const auto begun = frames_.Begin(waited.frame);
        HORO_INVARIANT(begun == XRFrameStatus::Ok);
        auto status = step.failure == Begin ? XRFrameStatus::Unavailable : XRFrameStatus::Ok;
        if (status == XRFrameStatus::Ok && step.shouldRender)
            status = RenderFrame(step, waited.frame, outcome);
        else
            outcome.frame = frames_.Snapshot();
        if (status == XRFrameStatus::Ok && step.failure == End)
            status = XRFrameStatus::Unavailable;
        // View loss may already have aborted rendering before the injected end failure.
        if (status != XRFrameStatus::Ok && frames_.Snapshot().renderAdmitted) {
            const auto aborted = frames_.Abort(waited.frame);
            HORO_INVARIANT(aborted == XRFrameStatus::Ok);
        }
        const auto ended = frames_.End(waited.frame, status == XRFrameStatus::Ok && outcome.frame.releasedImages != 0 ? 1U : 0U);
        HORO_INVARIANT(ended == XRFrameStatus::Ok);
        return status;
    }

    /** @copydoc XRFakeRuntime::RenderFrame */
    XRFrameStatus XRFakeRuntime::RenderFrame(const XRFakeStep &step, const XRFrameId &frame, XRFakeOutcome &outcome) noexcept {
        using enum XRFakeFailure;
        const XRSwapchainImageId image{{frame.session, {.index = 1, .generation = 1}}, {.index = 1, .generation = 1}};
        auto status = step.failure == Locate ? XRFrameStatus::Unavailable : frames_.LocateViews(frame, step.viewCount);
        const auto incompleteView = [](const auto &view) {
            return view->Components().loss != XRTrackingLossState::None;
        };
        if (status == XRFrameStatus::Ok && std::ranges::any_of(std::span{step.views}.first(step.viewCount), incompleteView)) {
            outcome.frame = frames_.Snapshot();
            if (step.failure != End)
                outcome.failure = None;
            const auto aborted = frames_.Abort(frame);
            HORO_INVARIANT(aborted == XRFrameStatus::Ok);
            return XRFrameStatus::Ok;
        }
        bool acquired = false;
        bool released = false;
        if (status == XRFrameStatus::Ok) {
            status = step.failure == Acquire ? XRFrameStatus::Unavailable : frames_.Acquire(frame, image);
            acquired = status == XRFrameStatus::Ok;
        }
        if (status == XRFrameStatus::Ok) {
            const std::array images{image};
            status = step.failure == Submit ? XRFrameStatus::Unavailable : frames_.Submit(frame, images);
        }
        if (status == XRFrameStatus::Ok) {
            status = step.failure == Release ? XRFrameStatus::Unavailable : frames_.Release(frame, image);
            released = status == XRFrameStatus::Ok;
        }
        outcome.frame = frames_.Snapshot();
        if (status != XRFrameStatus::Ok) {
            const auto aborted = frames_.Abort(frame);
            HORO_INVARIANT(aborted == XRFrameStatus::Ok);
            if (acquired && !released) {
                const auto release = frames_.Release(frame, image);
                HORO_INVARIANT(release == XRFrameStatus::Ok);
            }
        }
        return status;
    }

    XRFakeOutcome XRFakeRuntime::BeginStep(const XRSessionId &session) const {
        XRFakeOutcome outcome;
        if (!sessions_.IsOwnerThread()) {
            outcome.status = XRFrameStatus::WrongThread;
            return outcome;
        }
        outcome.nextStep = cursor_;
        outcome.session = sessions_.Snapshot();
        if (shutdown_)
            outcome.status = XRFrameStatus::Shutdown;
        else if (!session.IsValid())
            outcome.status = XRFrameStatus::InvalidInput;
        // Idle withdraws the frame publication, but Ready still addresses the retained native owner.
        else if (session != sessions_.ownedSession_ || outcome.session.state == XRSessionState::Lost)
            outcome.status = XRFrameStatus::StaleSession;
        else
            outcome.status = XRFrameStatus::Ok;
        return outcome;
    }

    /** @copydoc XRFakeRuntime::Step */
    XRFakeOutcome XRFakeRuntime::Step(const XRSessionId &session) {
        auto outcome = BeginStep(session);
        if (outcome.status != XRFrameStatus::Ok)
            return outcome;
        if (cursor_ >= script_.size()) {
            outcome.status = XRFrameStatus::Unavailable;
            return outcome;
        }
        return ConsumeStep(session, script_[cursor_], std::move(outcome));
    }

    /** @copydoc XRFakeRuntime::Step(const XRSessionId &, const XRFakeStep &) */
    XRFakeOutcome XRFakeRuntime::Step(const XRSessionId &session, const XRFakeStep &step) {
        auto outcome = BeginStep(session);
        if (outcome.status != XRFrameStatus::Ok)
            return outcome;
        if (!script_.empty()) {
            outcome.status = XRFrameStatus::OutOfOrder;
            return outcome;
        }
        outcome.status = ValidateStep(step, session);
        if (outcome.status != XRFrameStatus::Ok)
            return outcome;
        return ConsumeStep(session, step, std::move(outcome));
    }

    XRFakeOutcome XRFakeRuntime::ConsumeStep(const XRSessionId &session, const XRFakeStep &step, XRFakeOutcome outcome) {
        if (!timeline_.Accepts(step)) {
            outcome.status = XRFrameStatus::InvalidInput;
            return outcome;
        }
        if (step.event && !sessions_.ApplyEvent(session, *step.event).HasValue()) {
            outcome.status = XRFrameStatus::OutOfOrder;
            return outcome;
        }
        outcome.consumed = true;
        outcome.nextStep = ++cursor_;
        timeline_.Record(step);
        outcome.session = sessions_.Snapshot();
        outcome.status = step.executeFrame ? RunFrame(step, session, outcome) : XRFrameStatus::Ok;
        if (outcome.status == XRFrameStatus::Ok && step.executeFrame)
            PublishEvidence(step, outcome);
        return outcome;
    }

    /** @copydoc XRFakeRuntime::PublishEvidence */
    void XRFakeRuntime::PublishEvidence(const XRFakeStep &step, XRFakeOutcome &outcome) noexcept {
        outcome.viewCount = step.viewCount;
        outcome.views = step.views;
        outcome.actionSampleTime = step.actionSampleTime;
        outcome.actionCount = step.actionCount;
        for (std::uint32_t i = 0; i < outcome.actionCount; ++i) {
            outcome.actions[i] = step.actions[i];
            if (!outcome.session.admitsActions) {
                outcome.actions[i].active = false;
                outcome.actions[i].value = {};
            }
        }
    }

    /** @copydoc XRFakeRuntime::Snapshot */
    XRSessionSnapshot XRFakeRuntime::Snapshot() const noexcept {
        return sessions_.Snapshot();
    }

    /** @copydoc XRFakeRuntime::Shutdown */
    void XRFakeRuntime::Shutdown() noexcept {
        if (!sessions_.IsOwnerThread() || shutdown_)
            return;
        frames_.Shutdown();
        sessions_.Shutdown();
        script_.clear();
        cursor_ = 0;
        shutdown_ = true;
    }
}  // namespace Horo::XR
