#include "Horo/Runtime/Save/RuntimeSaveSession.h"

#include "Horo/Foundation/Logging/LogContext.h"
#include "Horo/Runtime/Save/SaveErrors.h"
#include "RuntimeSaveSessionInternal.h"

#include <mutex>
#include <new>
#include <utility>

namespace Horo::Runtime {
    namespace {
        using RuntimeSaveSessionDetail::Work;

        /** @brief Holds the existing owner transition fence across host callbacks and resets it on every exit. */
        class MutationScope final {
        public:
            explicit MutationScope(bool &active) noexcept : active_(active) {
                active_ = true;
            }

            ~MutationScope() {
                active_ = false;
            }

            MutationScope(const MutationScope &) = delete;
            MutationScope &operator=(const MutationScope &) = delete;

        private:
            bool &active_;
        };

        /** @brief Reads detached settlement without admitting a nested public owner operation. */
        bool Settled(const std::shared_ptr<Work> &work) {
            if (!work || !work->job)
                return true;
            const auto snapshot = work->job->Snapshot();
            return snapshot && snapshot->state != JobState::Queued && snapshot->state != JobState::Running;
        }

        /** @brief Only the original producer and settled ownership can release a gameplay hold. */
        SaveLoadDisposition LoadDisposition(const SaveOperationSnapshot &operation, const std::shared_ptr<Work> &work) {
            using enum SaveLoadDisposition;
            if (!operation.IsTerminal())
                return Loading;
            if (!Settled(work) || !RuntimeSaveSessionDetail::RestoreSettled(*work))
                return Settling;
            if (operation.state == SaveOperationState::Completed && operation.commit == SaveOperationCommitOutcome::Committed)
                return Activated;
            if (operation.commit != SaveOperationCommitOutcome::NotCommitted)
                return RecoveryRequired;
            switch (work->presentation.failure) {
                case SaveLoadFailurePolicy::PreserveActiveRuntime:
                    return ReturnToGame;
                case SaveLoadFailurePolicy::NoActiveRuntime:
                    return NoActiveRuntime;
                case SaveLoadFailurePolicy::RecoveryFlow:
                    return RecoveryRequired;
            }
            return RecoveryRequired;
        }

        /** @brief Reuses the existing typed lifecycle errors. */
        Result<void> Failure(const ErrorCodeDescriptor &code) {
            return Result<void>::Failure(MakeError(code));
        }

        /** @brief Publishes original failure unless cancellation won first; commit errors retain uncertainty. */
        Result<void> Fail(Work &work, Error error, SaveOperationCommitOutcome outcome = SaveOperationCommitOutcome::NotCommitted) {
            return RuntimeSaveSessionDetail::FailOwned(work, std::move(error), outcome);
        }

        /** @brief Executes detached preparation/publication; cancellation linearizes at the existing commit gate. */
        Result<void> Write(Work &work, const CancellationToken &cancellation) {
            if (work.producer.PublishProgress(SaveOperationStage::Serializing, {}) != SaveOperationTransitionResult::Applied)
                return JobCancelled();
            auto prepared = [&] {
                const Log::ScopedDiagnosticSuppression suppressWriterDiagnostics;
                return work.writer->Prepare(work.capture, cancellation);
            }();
            if (prepared.HasError())
                return Fail(work, std::move(prepared).ErrorValue());
            if (cancellation.IsCancellationRequested()) {
                (void)work.handle.RequestCancellation();
                (void)work.producer.ObserveCancellation();
                return JobCancelled();
            }
            if (work.producer.PublishProgress(SaveOperationStage::WritingTemporary, {1, 1}) != SaveOperationTransitionResult::Applied)
                return JobCancelled();
            if (work.producer.BeginCommit() != SaveCommitGateResult::Entered)
                return JobCancelled();
            try {
                auto committed = [&] {
                    const Log::ScopedDiagnosticSuppression suppressWriterDiagnostics;
                    return work.writer->Commit();
                }();
                if (committed.HasError())
                    return Fail(work, std::move(committed).ErrorValue(), SaveOperationCommitOutcome::Unknown);
            } catch (...) {
                return Fail(work, MakeError(SaveErrors::LifecycleCallbackFailed), SaveOperationCommitOutcome::Unknown);
            }
            (void)work.producer.Complete(SaveOperationCommitOutcome::Committed);
            return Result<void>::Success();
        }

        /** @brief Stages only detached input; all runtime-sensitive preparation stays on the owner. */
        Result<void> Read(Work &work, const CancellationToken &cancellation) {
            if (work.producer.PublishProgress(SaveOperationStage::VerifyingArchive, {}) != SaveOperationTransitionResult::Applied)
                return JobCancelled();
            auto staged = [&] {
                const Log::ScopedDiagnosticSuppression suppressSourceDiagnostics;
                return work.source->Stage(work.context, work.participants, cancellation);
            }();
            if (staged.HasError())
                return Fail(work, std::move(staged).ErrorValue());
            if (work.producer.ObserveCancellation() == SaveCancellationObservation::Cancelled)
                return JobCancelled();
            std::lock_guard lock(work.mutex);
            work.staging.emplace(std::move(staged).Value());
            return Result<void>::Success();
        }

        /** @brief Reject unauthorized or incompatible world operations before dispatching detached work. */
        Result<void> ValidateCheckpoint(const NetworkSaveCheckpoint &checkpoint, SaveOperationKind kind) {
            using enum NetworkSaveAuthority;
            if (checkpoint.authority != ServerLive && checkpoint.authority != ServerQuiesced)
                return Failure(SaveErrors::PolicyCapabilityUnsupported);
            if (!checkpoint.session || !checkpoint.checkpoint)
                return Failure(SaveErrors::GenerationStale);
            if (!checkpoint.protocol || checkpoint.protocol != checkpoint.checkpointProtocol)
                return Failure(SaveErrors::CommandIncompatible);
            if (kind == SaveOperationKind::Load && checkpoint.authority != ServerQuiesced)
                return Failure(SaveErrors::LifecycleUnavailable);
            return Result<void>::Success();
        }

        /** @brief Recheck authority at the final fallible boundary and transfer the peer baseline after all roots. */
        class NetworkPublication final : public IStagedRestoreAggregatePublication {
        public:
            NetworkPublication(IRuntimeNetworkSaveHost &host, OperationId operation, NetworkSaveCheckpoint checkpoint) noexcept
                : host_(host), operation_(operation), checkpoint_(checkpoint) {}

            Result<void> ValidateAndArm() override {
                if (host_.Observe(operation_) != checkpoint_)
                    return Failure(SaveErrors::RestoreActivationStale);
                return Result<void>::Success();
            }

            void PublishPrepared() noexcept override {
                host_.PublishResynchronization(operation_);
            }

        private:
            IRuntimeNetworkSaveHost &host_;
            OperationId operation_;
            NetworkSaveCheckpoint checkpoint_;
        };

        /** @brief The safe-point coordinator invokes only this synchronous owner-local executor. */
        class Executor final : public ISaveSafePointExecutor {
        public:
            explicit Executor(Work &work, IRuntimeNetworkSaveHost *network = nullptr, NetworkSaveCheckpoint checkpoint = {})
                : work_(work), network_(network), checkpoint_(checkpoint) {}

            Result<void> Capture(OperationId, SaveRuntimeGeneration) override {
                return Result<void>::Success();
            }

            Result<void> Restore(OperationId, SaveRuntimeGeneration generation) override {
                std::optional<RuntimeSaveRestoreStaging> staging;
                {
                    std::lock_guard lock(work_.mutex);
                    staging = std::move(work_.staging);
                    work_.staging.reset();
                }
                if (!staging)
                    return Failure(SaveErrors::CompletionInvalid);
                if (work_.handoff)
                    return RuntimeSaveSessionDetail::DeliverRestore(work_, std::move(*staging));
                auto created = StagedRestoreTransaction::Create(work_.context, std::move(work_.producer), work_.participants,
                                                                std::move(staging->participants));
                if (created.HasError())
                    return Result<void>::Failure(std::move(created).ErrorValue());
                auto transaction = std::move(created).Value();
                if (auto prepared = PrepareRestore(transaction, std::move(staging->references)); prepared.HasError())
                    return prepared;
                const StagedRestoreActivationEvidence evidence{generation.registry, generation.runtime, generation.scene};
                if (!network_)
                    return transaction.Activate(evidence);
                NetworkPublication publication(*network_, work_.context.operation, checkpoint_);
                return transaction.Activate(evidence, publication);
            }

        private:
            /** @brief Prepare detached state without allowing publication before the final authority check. */
            static Result<void> PrepareRestore(StagedRestoreTransaction &transaction,
                                               std::unique_ptr<IStagedRestoreReferenceResolver> references) {
                if (references) {
                    auto bound = transaction.SetReferenceResolver(std::move(references));
                    if (bound.HasError()) {
                        transaction.Rollback(bound.ErrorValue());
                        return bound;
                    }
                }
                return transaction.Prepare();
            }

            Work &work_;
            IRuntimeNetworkSaveHost *network_;
            NetworkSaveCheckpoint checkpoint_;
        };

        bool JobPending(JobState state) noexcept {
            return state == JobState::Queued || state == JobState::Running;
        }

        /** @brief Publish detached completion at most once; preserve original worker failure and outcome. */
        Result<void> PublishCompletion(Work &work, SaveSafePointCoordinator &safePoints, SaveRuntimeGeneration generation,
                                       const JobSnapshot &job) {
            if (work.completionPublished)
                return Result<void>::Success();
            const bool succeeded = job.state == JobState::Succeeded;
            auto completed = safePoints.PublishWorkerCompletion(
                {work.handle.Id(), generation, succeeded ? SaveWorkerCompletionOutcome::Succeeded : SaveWorkerCompletionOutcome::Failed,
                 succeeded ? std::optional<Error>{}
                           : std::optional<Error>{job.error.value_or(MakeError(SaveErrors::LifecycleCallbackFailed))}});
            work.completionPublished = true;
            if (completed.HasError())
                return Fail(work, std::move(completed).ErrorValue());
            if (!succeeded)
                return Fail(work, job.error.value_or(MakeError(SaveErrors::LifecycleCallbackFailed)));
            return Result<void>::Success();
        }

        /** @brief Activate staged restore through the same safe-point owner and forward its terminal error. */
        Result<void> CommitRestore(Work &work, SaveSafePointCoordinator &safePoints, SaveRuntimeGeneration generation,
                                   IRuntimeNetworkSaveHost *network, NetworkSaveCheckpoint checkpoint) {
            Executor executor(work, network, checkpoint);
            if (auto drained = safePoints.CommitAtSafePoint(RuntimePhase::CommitDeferredLifecycleChanges, generation, 1, executor);
                drained.HasError())
                return Result<void>::Failure(std::move(drained).ErrorValue());
            if (work.handoffFailure)
                return Result<void>::Failure(*work.handoffFailure);
            if (const auto result = work.handle.Snapshot(); result->terminalError)
                return Result<void>::Failure(*result->terminalError);
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc RuntimeSaveRequest::RuntimeSaveRequest */
    RuntimeSaveRequest::RuntimeSaveRequest(std::shared_ptr<Work> work) noexcept : work_(std::move(work)) {}

    /** @copydoc RuntimeSaveRequest::Operation */
    SaveOperationHandle RuntimeSaveRequest::Operation() const noexcept {
        return work_->handle;
    }

    /** @copydoc RuntimeSaveRequest::RequestCancellation */
    SaveCancellationRequestResult RuntimeSaveRequest::RequestCancellation() const noexcept {
        const auto result = work_->handle.RequestCancellation();
        if (result == SaveCancellationRequestResult::Requested || result == SaveCancellationRequestResult::AlreadyRequested)
            work_->cancellation.RequestCancellation();
        return result;
    }

    /** @copydoc RuntimeSaveSession::RuntimeSaveSession */
    RuntimeSaveSession::RuntimeSaveSession(JobSystem &jobs, SaveCaptureBarrier &barrier, SaveParticipantRegistrySnapshot participants,
                                           SaveRuntimeGeneration generation, RuntimeSaveCaptureLimits limits, JobResource workerLane,
                                           std::shared_ptr<SaveSafePointCoordinator> safePoints) noexcept
        : jobs_(jobs), barrier_(barrier), participants_(std::move(participants)), generation_(generation), limits_(limits),
          workerLane_(workerLane), safePoints_(std::move(safePoints)), owner_(std::this_thread::get_id()) {}

    /** @copydoc RuntimeSaveSession::Create */
    Result<std::unique_ptr<RuntimeSaveSession>> RuntimeSaveSession::Create(JobSystem &jobs, SaveCaptureBarrier &barrier,
                                                                           SaveParticipantRegistrySnapshot participants,
                                                                           SaveRuntimeGeneration generation,
                                                                           RuntimeSaveCaptureLimits limits, JobResource workerLane) {
        using Return = Result<std::unique_ptr<RuntimeSaveSession>>;
        if (!participants.IsValid() || !generation.IsValid() || participants.Generation() != generation.registry ||
            limits.maximumParticipants == 0 || limits.maximumParticipants > MaximumSaveParticipantCount ||
            (workerLane != JobResource::Cpu && workerLane != JobResource::Io))
            return Return::Failure(MakeError(SaveErrors::LifecycleInvalid));
        try {
            auto coordinator = SaveSafePointCoordinator::Create(generation, 1);
            if (coordinator.HasError())
                return Return::Failure(std::move(coordinator).ErrorValue());
            return Return::Success(
                std::unique_ptr<RuntimeSaveSession>(new RuntimeSaveSession(jobs, barrier, std::move(participants), generation, limits,
                                                                           workerLane, std::move(coordinator).Value())));
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }

    /** @copydoc RuntimeSaveSession::CreateSharedWorld */
    Result<std::unique_ptr<RuntimeSaveSession>> RuntimeSaveSession::CreateSharedWorld(std::shared_ptr<IRuntimeNetworkSaveHost> network,
                                                                                      JobSystem &jobs, SaveCaptureBarrier &barrier,
                                                                                      SaveParticipantRegistrySnapshot participants,
                                                                                      SaveRuntimeGeneration generation,
                                                                                      RuntimeSaveCaptureLimits limits,
                                                                                      JobResource workerLane) {
        if (!network)
            return Result<std::unique_ptr<RuntimeSaveSession>>::Failure(MakeError(SaveErrors::CompositionUnsupported));
        auto session = Create(jobs, barrier, std::move(participants), generation, limits, workerLane);
        if (session.HasValue())
            session.Value()->network_ = std::move(network);
        return session;
    }

    /** @copydoc RuntimeSaveSession::~RuntimeSaveSession */
    RuntimeSaveSession::~RuntimeSaveSession() {
        (void)Retire();
    }

    /** @copydoc RuntimeSaveSession::ValidateOwner */
    Result<void> RuntimeSaveSession::ValidateOwner() const {
        if (owner_ != std::this_thread::get_id())
            return Failure(SaveErrors::ThreadAffinityViolation);
        if (mutating_)
            return Failure(SaveErrors::LifecycleReentrant);
        return Result<void>::Success();
    }

    /** @copydoc RuntimeSaveSession::Admit */
    Result<std::shared_ptr<Work>> RuntimeSaveSession::Admit(SaveOperationDescriptor operation) {
        using Return = Result<std::shared_ptr<Work>>;
        if (closed_)
            return Return::Failure(MakeError(SaveErrors::LifecycleUnavailable));
        if (work_)
            return Return::Failure(MakeError(SaveErrors::OperationInProgress));
        CancellationSource cancellation(operation.parentCancellation);
        operation.parentCancellation = cancellation.Token();
        auto producer = CreateSaveOperation(operation);
        if (producer.HasError())
            return Return::Failure(std::move(producer).ErrorValue());
        if (network_) {
            checkpoint_ = network_->Observe(operation.operation);
            if (auto valid = ValidateCheckpoint(checkpoint_, operation.kind); valid.HasError())
                return Return::Failure(std::move(valid).ErrorValue());
        }
        auto work = std::make_shared<Work>(std::move(producer).Value(), std::move(cancellation));
        work->participants = participants_;
        work->context = {operation.operation, generation_.registry, generation_.runtime, generation_.scene, limits_.maximumParticipants};
        if (auto admitted = safePoints_->Admit(
                {operation.operation,
                 operation.kind == SaveOperationKind::Save ? SaveSafePointAction::Capture : SaveSafePointAction::Restore, generation_});
            admitted.HasError())
            return Return::Failure(std::move(admitted).ErrorValue());
        work_ = work;
        return Return::Success(std::move(work));
    }

    /** @copydoc RuntimeSaveSession::Save */
    Result<RuntimeSaveRequest> RuntimeSaveSession::Save(SaveOperationDescriptor operation, std::shared_ptr<IRuntimeSaveWriter> writer) {
        return Save(operation, std::move(writer), {});
    }

    /** @copydoc RuntimeSaveSession::Save */
    Result<RuntimeSaveRequest> RuntimeSaveSession::Save(SaveOperationDescriptor operation, std::shared_ptr<IRuntimeSaveWriter> writer,
                                                        std::shared_ptr<IRuntimeSaveCapturePreparation> preparation) {
        using Return = Result<RuntimeSaveRequest>;
        if (auto valid = ValidateOwner(); valid.HasError())
            return Return::Failure(std::move(valid).ErrorValue());
        const MutationScope mutation(mutating_);
        if (operation.kind != SaveOperationKind::Save || !writer)
            return Return::Failure(MakeError(SaveErrors::OperationInvalid));
        bool admittedHere = false;
        try {
            // Retain the admitted Work through capture callbacks and request construction.
            if (auto admitted = Admit(operation); admitted.HasError()) {
                return Return::Failure(std::move(admitted).ErrorValue());
            } else {
                admittedHere = true;
                work_->writer = std::move(writer);
                capturePreparation_ = std::move(preparation);
                capturePreparedFor_.reset();
                if (!capturePreparation_)
                    (void)RequestCaptureBarrier(*work_);
                return Return::Success(RuntimeSaveRequest(work_));
            }
        } catch (const std::bad_alloc &) {
            if (!admittedHere)
                return Return::Failure(MakeError(SaveErrors::OperationAllocationFailed));
            (void)Fail(*work_, MakeError(SaveErrors::OperationAllocationFailed));
            return Return::Success(RuntimeSaveRequest(work_));
        } catch (...) {
            if (!admittedHere)
                return Return::Failure(MakeError(SaveErrors::LifecycleCallbackFailed));
            (void)Fail(*work_, MakeError(SaveErrors::LifecycleCallbackFailed));
            return Return::Success(RuntimeSaveRequest(work_));
        }
    }

    /** @copydoc RuntimeSaveSession::Load */
    Result<RuntimeSaveRequest> RuntimeSaveSession::Load(SaveOperationDescriptor operation,
                                                        std::shared_ptr<IRuntimeSaveRestoreSource> source) {
        return Load(operation, std::move(source), {});
    }

    /** @copydoc RuntimeSaveSession::Load(SaveOperationDescriptor, std::shared_ptr<IRuntimeSaveRestoreSource>,
     * std::shared_ptr<IRuntimeSaveRestoreHandoff>) */
    Result<RuntimeSaveRequest> RuntimeSaveSession::Load(SaveOperationDescriptor operation,
                                                        std::shared_ptr<IRuntimeSaveRestoreSource> source,
                                                        std::shared_ptr<IRuntimeSaveRestoreHandoff> handoff) {
        return Load(operation, std::move(source), std::move(handoff), {});
    }

    /** @copydoc RuntimeSaveSession::Load(SaveOperationDescriptor, std::shared_ptr<IRuntimeSaveRestoreSource>,
     * std::shared_ptr<IRuntimeSaveRestoreHandoff>, SaveLoadPresentationPolicy) */
    Result<RuntimeSaveRequest> RuntimeSaveSession::Load(SaveOperationDescriptor operation,
                                                        std::shared_ptr<IRuntimeSaveRestoreSource> source,
                                                        std::shared_ptr<IRuntimeSaveRestoreHandoff> handoff,
                                                        const SaveLoadPresentationPolicy presentation) {
        using Return = Result<RuntimeSaveRequest>;
        if (auto valid = ValidateOwner(); valid.HasError())
            return Return::Failure(std::move(valid).ErrorValue());
        const MutationScope mutation(mutating_);
        if (operation.kind != SaveOperationKind::Load || !source)
            return Return::Failure(MakeError(SaveErrors::OperationInvalid));
        // An external handoff would bypass this session's final replication fence.
        if (network_ && handoff)
            return Return::Failure(MakeError(SaveErrors::CompositionUnsupported));
        if (presentation.surface > SaveLoadSurface::LoadingScreen || presentation.audio > SaveLoadAudio::PauseGameplay ||
            presentation.failure > SaveLoadFailurePolicy::RecoveryFlow)
            return Return::Failure(MakeError(SaveErrors::PolicyInvalid));
        try {
            // Dispatch may invoke host callbacks; keep the original admitted Work pinned until the request exists.
            if (auto admitted = Admit(operation); admitted.HasError()) {
                return Return::Failure(std::move(admitted).ErrorValue());
            } else {
                work_->presentation = presentation;
                work_->source = std::move(source);
                work_->handoff = std::move(handoff);
                (void)Dispatch(work_);
                return Return::Success(RuntimeSaveRequest(work_));
            }
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }

    /** @copydoc RuntimeSaveSession::LoadPresentation */
    Result<SaveLoadPresentation> RuntimeSaveSession::LoadPresentation(const RuntimeSaveRequest &request,
                                                                      const SaveRuntimeGeneration current) const {
        using Return = Result<SaveLoadPresentation>;
        if (auto valid = ValidateOwner(); valid.HasError())
            return Return::Failure(std::move(valid).ErrorValue());
        if (closed_)
            return Return::Failure(MakeError(SaveErrors::LifecycleUnavailable));
        if (current != generation_ || !work_ || request.work_ != work_)
            return Return::Failure(MakeError(SaveErrors::GenerationStale));
        if (!work_->source)
            return Return::Failure(MakeError(SaveErrors::OperationInvalid));
        const MutationScope mutation(mutating_);
        const auto operation = *work_->handle.Snapshot();
        SaveLoadPresentation result{.operation = operation.operation,
                                    .generation = generation_,
                                    .state = operation.state,
                                    .stage = operation.stage,
                                    .progress = operation.progress,
                                    .disposition = LoadDisposition(operation, work_)};
        if (result.HoldsGameplay()) {
            result.surface = work_->presentation.surface;
            result.audio = work_->presentation.audio;
        }
        return Return::Success(result);
    }

    /** @copydoc RuntimeSaveSession::Dispatch */
    Result<void> RuntimeSaveSession::Dispatch(const std::shared_ptr<Work> &work) {
        try {
            auto submitted = jobs_.SubmitResult({.parentCancellation = work->cancellation.Token(),
                                                 .operationId = work->handle.Id(),
                                                 .resource = workerLane_},
                                                [work](const CancellationToken &cancellation) {
                try {
                    return work->writer ? Write(*work, cancellation) : Read(*work, cancellation);
                } catch (const std::bad_alloc &) {
                    return Fail(*work, MakeError(SaveErrors::OperationAllocationFailed));
                } catch (...) {
                    return Fail(*work, MakeError(SaveErrors::LifecycleCallbackFailed));
                }
            });
            if (submitted.HasError())
                return Fail(*work, std::move(submitted).ErrorValue());
            work->job.emplace(std::move(submitted).Value());
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {
            return Fail(*work, MakeError(SaveErrors::OperationAllocationFailed));
        }
    }

    /** @copydoc RuntimeSaveSession::ReleaseBarrier */
    void RuntimeSaveSession::ReleaseBarrier() noexcept {
        if (!barrierPending_ || !work_)
            return;
        try {
            if (const auto state = barrier_.Snapshot(); state.HasValue() && state.Value().state == SaveBarrierState::Pending)
                (void)barrier_.Cancel(work_->handle.Id());
            (void)barrier_.Acknowledge(work_->handle.Id());
            barrierPending_ = false;
        } catch (...) { /* Teardown cannot allow a host clock callback to escape. */
        }
    }

    /** @copydoc RuntimeSaveSession::RequestCaptureBarrier */
    Result<void> RuntimeSaveSession::RequestCaptureBarrier(Work &work) {
        if (barrierPending_)
            return Result<void>::Success();
        if (auto requested = barrier_.Request(work.handle.Id(), generation_); requested.HasError())
            return Fail(work, requested.ErrorValue());
        barrierPending_ = true;
        return Result<void>::Success();
    }

    /** @brief Capture and release the owner barrier before dispatching detached save work. */
    Result<void> RuntimeSaveSession::CaptureAndDispatch(const RuntimeSaveCaptureProvenance &provenance) {
        const auto retained = work_;  // Exact admitted producer survives all owner preparation callbacks.
        auto &work = *retained;
        if (work.producer.ObserveCancellation() == SaveCancellationObservation::Cancelled) {
            ReleaseBarrier();
            return Result<void>::Success();
        }
        auto prepared = PrepareCaptureOwner(retained, provenance);
        if (prepared.HasError())
            return Result<void>::Failure(prepared.ErrorValue());
        if (!prepared.Value())
            return Result<void>::Success();
        if (auto requested = RequestCaptureBarrier(work); requested.HasError())
            return requested;
        if (network_ && network_->Observe(work.handle.Id()) != checkpoint_) {
            ReleaseBarrier();
            return Fail(work, MakeError(SaveErrors::GenerationStale));
        }
        (void)work.producer.PublishProgress(SaveOperationStage::CapturingSnapshot, {});
        auto outcome =
            barrier_.CaptureAtSafePoint(RuntimePhase::CommitDeferredLifecycleChanges, generation_, provenance, participants_, limits_);
        if (outcome.HasError())
            return Fail(work, std::move(outcome).ErrorValue());
        if (!outcome.Value().capture) {
            if (outcome.Value().barrier.state == SaveBarrierState::Pending)
                return Result<void>::Success();
            return Fail(work, outcome.Value().error ? *outcome.Value().error : MakeError(SaveErrors::LifecycleUnavailable));
        }
        work.capture = *outcome.Value().capture;
        capturePreparation_.reset();
        capturePreparedFor_.reset();
        ReleaseBarrier();
        Executor executor(work);
        if (auto drained = safePoints_->CommitAtSafePoint(RuntimePhase::CommitDeferredLifecycleChanges, generation_, 1, executor);
            drained.HasError())
            return Fail(work, std::move(drained).ErrorValue());
        return Dispatch(work_);
    }

    /** @copydoc RuntimeSaveSession::Pump */
    Result<void> RuntimeSaveSession::Pump(const RuntimeSaveCaptureProvenance &provenance) {
        if (!work_)
            return Result<void>::Success();
        auto &work = *work_;
        if (work.handle.Snapshot()->IsTerminal()) {
            ReleaseBarrier();
            return Result<void>::Success();
        }
        if (work.handoffAttempted) {
            RuntimeSaveSessionDetail::PollRestoreCancellation(work);
            return Result<void>::Success();
        }
        if (!work.job)
            return work.writer ? CaptureAndDispatch(provenance) : Result<void>::Success();
        const auto job = work.job->Snapshot();
        if (!job || JobPending(job->state))
            return Result<void>::Success();
        if (auto completed = PublishCompletion(work, *safePoints_, generation_, *job); completed.HasError())
            return completed;
        if (!work.writer)
            return CommitRestore(work, *safePoints_, generation_, network_.get(), checkpoint_);
        return Result<void>::Success();
    }

    /** @copydoc RuntimeSaveSession::CommitAtSafePoint */
    Result<void> RuntimeSaveSession::CommitAtSafePoint(RuntimePhase phase, SaveRuntimeGeneration current,
                                                       const RuntimeSaveCaptureProvenance &provenance) {
        if (auto valid = ValidateOwner(); valid.HasError())
            return valid;
        if (closed_)
            return Failure(SaveErrors::LifecycleUnavailable);
        if (phase != RuntimePhase::CommitDeferredLifecycleChanges)
            return Failure(SaveErrors::SafePointInvalid);
        const MutationScope mutation(mutating_);
        if (current != generation_) {
            (void)RetireInternal();
            return Failure(SaveErrors::GenerationStale);
        }

        try {
            return Pump(provenance);
        } catch (const std::bad_alloc &) {
            return work_ ? Fail(*work_, MakeError(SaveErrors::OperationAllocationFailed)) : Failure(SaveErrors::OperationAllocationFailed);
        } catch (...) {
            return work_ ? Fail(*work_, MakeError(SaveErrors::LifecycleCallbackFailed)) : Failure(SaveErrors::LifecycleCallbackFailed);
        }
    }

    /** @copydoc RuntimeSaveSession::Retire */
    Result<void> RuntimeSaveSession::Retire() {
        if (owner_ == std::this_thread::get_id() && preparingCapture_) {
            retireAfterCapturePreparation_ = true;
            if (work_) {
                (void)work_->handle.RequestCancellation();
                work_->cancellation.RequestCancellation();
            }
            return Result<void>::Success();
        }
        if (auto valid = ValidateOwner(); valid.HasError())
            return valid;
        const MutationScope mutation(mutating_);
        return RetireInternal();
    }

    /** @copydoc RuntimeSaveSession::RetireInternal */
    Result<void> RuntimeSaveSession::RetireInternal() {
        closed_ = true;
        capturePreparation_.reset();
        capturePreparedFor_.reset();
        if (work_) {
            RuntimeSaveSessionDetail::CancelRestore(*work_);
            work_->cancellation.RequestCancellation();
            if (work_->job)
                (void)work_->job->RequestCancel();
        }
        ReleaseBarrier();
        return safePoints_->BeginShutdown();
    }

    /** @copydoc RuntimeSaveSession::IsSettled */
    bool RuntimeSaveSession::IsSettled() const {
        if (owner_ != std::this_thread::get_id() || mutating_)
            return false;
        const MutationScope mutation(mutating_);
        return Settled(work_) && (!work_ || RuntimeSaveSessionDetail::RestoreSettled(*work_));
    }

    /** @copydoc RuntimeSaveSession::Acknowledge */
    Result<void> RuntimeSaveSession::Acknowledge() {
        if (auto valid = ValidateOwner(); valid.HasError())
            return valid;
        const MutationScope mutation(mutating_);
        if (!work_ || !work_->handle.Snapshot()->IsTerminal() || !Settled(work_) || !RuntimeSaveSessionDetail::RestoreSettled(*work_))
            return Failure(SaveErrors::OperationInProgress);
        ReleaseBarrier();
        // Prepare a successor before retiring records which may still await final worker polling.
        auto coordinator = SaveSafePointCoordinator::Create(generation_, 1);
        if (coordinator.HasError())
            return Result<void>::Failure(std::move(coordinator).ErrorValue());
        (void)safePoints_->BeginShutdown();
        safePoints_ = std::move(coordinator).Value();
        work_.reset();
        capturePreparation_.reset();
        capturePreparedFor_.reset();
        return Result<void>::Success();
    }
}  // namespace Horo::Runtime
