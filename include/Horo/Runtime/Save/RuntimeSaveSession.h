#pragma once
/** @file RuntimeSaveSession.h
 * @brief Explicit runtime capture, detached work and safe-point restore orchestration.
 */
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Runtime/Save/SaveCaptureBarrier.h"
#include "Horo/Runtime/Save/SaveRestoreTransaction.h"

#include <optional>

namespace Horo::Runtime {
    /** @brief Current host role and replication state for the requested world. */
    enum class NetworkSaveAuthority : std::uint8_t {
        Unavailable,
        Client,
        ServerLive,
        ServerQuiesced
    };

    /** @brief Host-owned evidence for a shared-world operation, never selected by a client or deserialized as authority. */
    struct NetworkSaveCheckpoint final {
        std::uint64_t session{};            /**< Current replication incarnation, changed on disconnect or session replacement. */
        std::uint64_t checkpoint{};         /**< Exact immutable checkpoint pinned by the host for the operation. */
        std::uint32_t protocol{};           /**< Active negotiated protocol. */
        std::uint32_t checkpointProtocol{}; /**< Verified protocol required by the selected checkpoint. */
        NetworkSaveAuthority authority{};   /**< Only quiesced servers may replace a shared world. */
        [[nodiscard]] constexpr auto operator<=>(const NetworkSaveCheckpoint &) const noexcept = default;
    };

    /** @brief Network owner bound to a shared-world session. Client-local profiles use independent profile storage.
     * @details Owner-lane only. Pin the operation's source through completion and keep peers quiescent through
     * restore publication. On failure discard the staged checkpoint and retain the prior replication incarnation.
     */
    class IRuntimeNetworkSaveHost {
    public:
        virtual ~IRuntimeNetworkSaveHost() = default;
        /** @brief Read current host evidence without side effects. @param operation Exact host-issued request.
         * @return Current checkpoint or empty evidence after revocation. */
        [[nodiscard]] virtual NetworkSaveCheckpoint Observe(OperationId operation) const noexcept = 0;
        /** @brief Fence old packets and prediction history after every restored participant has published.
         * @param operation Exact committed request. @details Transfer preallocated resync state without callbacks or I/O.
         * Resume traffic only after peers have synchronized to the new baseline.
         */
        virtual void PublishResynchronization(OperationId operation) noexcept = 0;
    };

    /** @brief One operation-owned worker adapter; no live runtime or editor document may be borrowed.
     * @details Prepare receives only detached immutable state and must perform every fallible prepublication step.
     * Commit publishes that preparation transactionally after the operation's cancellation gate. Success certifies
     * publication; an error conservatively reports Unknown publication. Archive/storage policy belongs to this adapter.
     * Both methods run on the selected JobSystem lane and must not call session-owner APIs.
     * The adapter and all its leases may outlive the session. Last-reference destruction can run on a worker
     * or owner thread; teardown must be thread-safe and must not borrow thread-affine runtime owners.
     */
    class IRuntimeSaveWriter {
    public:
        virtual ~IRuntimeSaveWriter() = default;
        /** @brief Prepare detached state. @param snapshot Owned immutable capture. @param cancellation Worker cancellation.
         * @return Success or original typed preparation failure; no publication may occur here. */
        [[nodiscard]] virtual Result<void> Prepare(const RuntimeSaveSnapshot &snapshot, const CancellationToken &cancellation) = 0;
        /** @brief Publish prepared state once. @return Success or original failure with potentially unknown publication. */
        [[nodiscard]] virtual Result<void> Commit() = 0;
    };

    /** @brief Actual owner-side evidence observed after cold preparation, not a copied callback input echo. */
    struct RuntimeSaveCapturePreparationEvidence final {
        SaveRuntimeGeneration generation;
        RuntimeSaveCaptureProvenance provenance;
        bool ready{true}; /**< False defers this SAME admitted request after actual cancellation/generation/provenance checks.
            It caches no preparation, captures nothing, dispatches no worker and grants no new operation/commit authority.
            The owner must re-observe current evidence at later safe points; cancellation/retirement remain available. */
        [[nodiscard]] auto operator<=>(const RuntimeSaveCapturePreparationEvidence &) const noexcept = default;
    };

    /** @brief One exact admitted Save request; the handle permits observation/cancellation but grants no producer authority. */
    struct RuntimeSaveCapturePreparationContext final {
        SaveOperationHandle operation;
        RuntimeSaveCapturePreparationEvidence expected;
        CancellationToken cancellation;
    };

    /** @brief Optional cold owner preparation immediately before the EXISTING capture barrier.
     * Never dispatched to a worker. Prepare may allocate bounded private capture storage but must not mutate canonical live state.
     * Return freshly observed actual owner generations/provenance after all preparation. ready=false truthfully waits for
     * an actual owner publication; stale evidence still fails rather than waiting. No mutex is held across this callback.
     * The host/session/barrier must outlive the synchronous call; destroying them reentrantly is not an admitted operation.
     * Reentrant owner calls reject; Retire during this specific callback requests cancellation and defers actual teardown until return.
     */
    class IRuntimeSaveCapturePreparation {
    public:
        virtual ~IRuntimeSaveCapturePreparation() = default;
        [[nodiscard]] virtual Result<RuntimeSaveCapturePreparationEvidence> Prepare(const RuntimeSaveCapturePreparationContext &) = 0;
    };

    /** @brief Operation-owned detached restore staging; rollback is owned by the existing restore transaction.
     * @details Receipts, resolver and all leases may outlive the session. Before owner-side preparation, their
     * destruction must be safe on worker or owner threads; no thread-affine runtime retirement may be assumed.
     */
    struct RuntimeSaveRestoreStaging final {
        std::vector<std::unique_ptr<IStagedRestoreParticipant>> participants;
        std::unique_ptr<IStagedRestoreReferenceResolver> references;
    };

    /** @brief Worker-side input adapter shared by packaged, headless and Editor hosts.
     * @details Own all archive/data/module leases; never borrow mutable world state. Stage constructs inactive receipts;
     * their Decode/Validate/Instantiate/Apply/Fixup and publication run later on the owner safe point.
     * Source and lease destruction may occur on either the worker or owner thread after session retirement;
     * they must own their lifetimes and support thread-safe teardown.
     */
    class IRuntimeSaveRestoreSource {
    public:
        virtual ~IRuntimeSaveRestoreSource() = default;
        /** @brief Resolve detached input into bounded staging. @param context Exact target generations and operation.
         * @param participants Pinned canonical registry. @param cancellation Cooperative worker cancellation.
         * @return Receipts/resolver or original typed failure. */
        [[nodiscard]] virtual Result<RuntimeSaveRestoreStaging> Stage(const StagedRestoreContext &context,
                                                                      const SaveParticipantRegistrySnapshot &participants,
                                                                      const CancellationToken &cancellation) = 0;
    };

    /** @brief One original operation producer and detached restore ownership delivered on the session owner thread.
     * @details Accept may move these fields into its actual inactive Scene owner. No reference to this borrowed packet may escape.
     * Source and registry leases must accompany receipts until candidate retirement, including failure after transfer.
     */
    struct RuntimeSavePreparedRestore final {
        StagedRestoreContext context;
        SaveParticipantRegistrySnapshot participants;
        SaveOperationController operation;
        RuntimeSaveRestoreStaging staging;
        std::shared_ptr<IRuntimeSaveRestoreSource> sourceLease;
    };

    /** @brief Owner-safe alternate publication owner for the same load operation, never a second transaction or producer.
     * @details Accept runs once after detached worker settlement at CommitDeferredLifecycleChanges, without a staging lock.
     * Success requires moving the sole producer into actual candidate ownership. Failure before that move leaves ownership
     * with the session; failure or exception afterwards must retain the candidate and its original operation until actual
     * cancellation/retirement. Cancel and IsSettled run only on the session owner thread, are bounded and never wait.
     * Destruction may occur on any thread: retain safe owned leases and never borrow a thread-affine owner's teardown.
     */
    class IRuntimeSaveRestoreHandoff {
    public:
        virtual ~IRuntimeSaveRestoreHandoff() = default;
        /** @brief Takes the original producer, receipts and leases exactly once. @param prepared Owner-call-only borrowed packet.
         * @return Accepted ownership or original failure; a failure must not discard a previously taken candidate silently. */
        [[nodiscard]] virtual Result<void> Accept(RuntimeSavePreparedRestore &prepared) = 0;
        /** @brief Idempotently requests cancellation/retirement without waiting or inventing completion. */
        virtual void Cancel() noexcept = 0;
        /** @brief Reports actual delegate/candidate lease quiescence. @return True only when retirement is genuinely settled. */
        [[nodiscard]] virtual bool IsSettled() const noexcept = 0;
    };

    namespace RuntimeSaveSessionDetail {
        struct Work;
    }

    /** @brief Copyable thread-safe progress, cancellation and exactly-once completion observation capability. */
    class RuntimeSaveRequest final {
    public:
        /** @brief Read the existing canonical operation handle. @return Owned polling/completion capability. */
        [[nodiscard]] SaveOperationHandle Operation() const noexcept;
        /** @brief Cancel both lifecycle and detached work without waiting. @return Canonical cancellation disposition. */
        [[nodiscard]] SaveCancellationRequestResult RequestCancellation() const noexcept;

    private:
        friend class RuntimeSaveSession;
        explicit RuntimeSaveRequest(std::shared_ptr<RuntimeSaveSessionDetail::Work> work) noexcept;
        std::shared_ptr<RuntimeSaveSessionDetail::Work> work_;
    };

    /** @brief Host-owned visual treatment. None supports the same restore lifecycle in headless compositions. */
    enum class SaveLoadSurface : std::uint8_t {
        None,
        Overlay,
        LoadingScreen
    };

    /** @brief Semantic request to the host's mixer. Preserve relinquishes only the load-owned override. */
    enum class SaveLoadAudio : std::uint8_t {
        Preserve,
        DuckGameplay,
        PauseGameplay
    };

    /** @brief Explicit host decision for a load that fails or is cancelled before activation. */
    enum class SaveLoadFailurePolicy : std::uint8_t {
        NoActiveRuntime,
        PreserveActiveRuntime, /**< Host certifies a usable prior runtime for this generation. */
        RecoveryFlow           /**< Request separate host recovery without activating a fallback here. */
    };

    /** @brief Immutable load-time choices. Defaults support a headless initial load with no playable fallback. */
    struct SaveLoadPresentationPolicy final {
        SaveLoadSurface surface{SaveLoadSurface::None};
        SaveLoadAudio audio{SaveLoadAudio::Preserve};
        SaveLoadFailurePolicy failure{SaveLoadFailurePolicy::NoActiveRuntime};
    };

    /** @brief Host transition decision derived from the original operation and actual worker/candidate settlement. */
    enum class SaveLoadDisposition : std::uint8_t {
        Loading,
        Settling,
        Activated,
        ReturnToGame,
        NoActiveRuntime,
        RecoveryRequired
    };

    /** @brief The host keeps servicing lifecycle and presentation while gameplay time is frozen. */
    enum class SaveLoadClockPolicy : std::uint8_t {
        UnscaledPresentation,
        ReleaseWithFreshBaseline
    };

    /** @brief Detached, read-only host request. Dismissing a surface never owns cancellation, acknowledgement or activation. */
    struct SaveLoadPresentation final {
        OperationId operation{};
        SaveRuntimeGeneration generation;
        SaveOperationState state{SaveOperationState::Queued};
        SaveOperationStage stage{SaveOperationStage::Queued};
        SaveOperationProgress progress;
        SaveLoadDisposition disposition{SaveLoadDisposition::Loading};
        SaveLoadSurface surface{SaveLoadSurface::None};
        SaveLoadAudio audio{SaveLoadAudio::Preserve};

        /** @brief Controls only the load-owned simulation pause and gameplay input suppression.
         * @return True while the host must hold both. Releasing this hold preserves independent pauses and input restrictions.
         */
        [[nodiscard]] constexpr bool HoldsGameplay() const noexcept {
            return disposition != SaveLoadDisposition::Activated && disposition != SaveLoadDisposition::ReturnToGame;
        }

        /** @brief Prevents loading time from accumulating gameplay catch-up.
         * @return Unscaled presentation while held. Reset the simulation baseline once on the release edge.
         */
        [[nodiscard]] constexpr SaveLoadClockPolicy ClockPolicy() const noexcept {
            return HoldsGameplay() ? SaveLoadClockPolicy::UnscaledPresentation : SaveLoadClockPolicy::ReleaseWithFreshBaseline;
        }
    };

    /** @brief One owner-thread runtime/scene/registry incarnation, independent of editor persistence.
     * @details At most one operation is retained until Acknowledge, including settled terminal work. Requests return
     * before capture/I/O; polling/cancellation/observation are thread-safe through RuntimeSaveRequest. Submission,
     * pumping, retirement and acknowledgement require the construction thread. The host owns the supplied actual
     * capture barrier, registers all four domains and every capture owner, and publishes genuine mutation/epoch
     * evidence. No readiness, content-install proof or Scene/world authority is fabricated by this service.
     * Worker closures own all request inputs and registry/adapter leases, never this session. Retire closes admission
     * without waiting; wait for IsSettled before releasing external module/runtime owners. Destruction retires safely,
     * while outstanding detached work retains its owned leases. Recompose after Scene/module generation replacement.
     */
    class RuntimeSaveSession final {
    public:
        /** @brief Compose an offline session against explicit runtime owners. @param jobs Scheduler outliving this session.
         * @param barrier Actual host mutation/epoch authority outliving this session.
         * @param participants Actual pinned current registry snapshot. @param generation Exact active incarnation.
         * @param limits Qualified capture bounds. @param workerLane Explicit CPU or dedicated I/O lane.
         * @return Session or typed generation/configuration/allocation error. */
        [[nodiscard]] static Result<std::unique_ptr<RuntimeSaveSession>> Create(JobSystem &jobs, SaveCaptureBarrier &barrier,
                                                                                SaveParticipantRegistrySnapshot participants,
                                                                                SaveRuntimeGeneration generation,
                                                                                RuntimeSaveCaptureLimits limits = {},
                                                                                JobResource workerLane = JobResource::Cpu);
        /** @brief Bind shared-world capture and restore to a trusted network owner.
         * @param network Required owner of peer quiescence and baseline publication.
         * @param jobs Scheduler outliving this session. @param barrier Host mutation authority.
         * @param participants Pinned registry. @param generation Exact runtime incarnation.
         * @param limits Capture bounds. @param workerLane Detached work lane.
         * @return Bound session or typed composition error. A missing owner never enables offline behavior.
         */
        [[nodiscard]] static Result<std::unique_ptr<RuntimeSaveSession>> CreateSharedWorld(std::shared_ptr<IRuntimeNetworkSaveHost> network,
                                                                                           JobSystem &jobs, SaveCaptureBarrier &barrier,
                                                                                           SaveParticipantRegistrySnapshot participants,
                                                                                           SaveRuntimeGeneration generation,
                                                                                           RuntimeSaveCaptureLimits limits = {},
                                                                                           JobResource workerLane = JobResource::Cpu);
        /** @brief Retire on the construction thread; detached closures retain their owned leases. */
        ~RuntimeSaveSession();
        RuntimeSaveSession(const RuntimeSaveSession &) = delete;
        RuntimeSaveSession &operator=(const RuntimeSaveSession &) = delete;
        /** @brief Admit capture and detached publication without callbacks or waiting.
         * @param operation Fresh host-issued OperationStore descriptor of kind Save. @param writer Owned publication adapter.
         * @return Thread-safe request or typed busy/identity/lifecycle failure. */
        [[nodiscard]] Result<RuntimeSaveRequest> Save(SaveOperationDescriptor operation, std::shared_ptr<IRuntimeSaveWriter> writer);
        /** @brief Adds explicit owner-only cold preparation for this SAME request; the two-argument form is unchanged.
         * Preparation repeats while unready or when actual provenance changes, and never after capture dispatch.
         * A selected preparation starts the original quiescence deadline only once ready; a begun barrier is never restarted.
         * Null preparation retains immediate admission-time barrier request behavior.
         */
        [[nodiscard]] Result<RuntimeSaveRequest> Save(SaveOperationDescriptor, std::shared_ptr<IRuntimeSaveWriter>,
                                                      std::shared_ptr<IRuntimeSaveCapturePreparation>);
        /** @brief Admit detached input staging and owner-safe-point restore.
         * @param operation Fresh host-issued descriptor of kind Load. @param source Owned detached staging adapter.
         * @return Thread-safe request or typed scheduler/admission failure. */
        [[nodiscard]] Result<RuntimeSaveRequest> Load(SaveOperationDescriptor operation, std::shared_ptr<IRuntimeSaveRestoreSource> source);
        /** @brief Admits the same detached load but delegates publication to one explicit owner-safe aggregate owner.
         * @param operation Fresh host-issued Load descriptor. @param source Owned authentic detached staging adapter.
         * @param handoff Owned Scene/aggregate bridge retaining all candidate/module lifetimes through cancellation and settlement.
         * @return Original request handle; handoff success alone never means that restore has committed.
         * @details The two-argument Load retains its existing direct transaction behavior. Acknowledge requires the original
         * operation to be terminal and both the worker and handoff to be settled. No Scene/backend type leaks into this seam.
         */
        [[nodiscard]] Result<RuntimeSaveRequest> Load(SaveOperationDescriptor operation, std::shared_ptr<IRuntimeSaveRestoreSource> source,
                                                      std::shared_ptr<IRuntimeSaveRestoreHandoff> handoff);
        /** @brief Admits the same staged restore with immutable host presentation and failure choices.
         * @param operation Fresh Load descriptor. @param source Detached input staging adapter.
         * @param handoff Optional aggregate owner. Null selects the existing direct staged transaction.
         * @param presentation Host policy. Acquire the gameplay hold on admission before the next simulation tick.
         * @return Original request or typed admission error. Presentation creates no second operation.
         */
        [[nodiscard]] Result<RuntimeSaveRequest> Load(SaveOperationDescriptor operation, std::shared_ptr<IRuntimeSaveRestoreSource> source,
                                                      std::shared_ptr<IRuntimeSaveRestoreHandoff> handoff,
                                                      SaveLoadPresentationPolicy presentation);
        /** @brief Polls the exact retained load on the owner thread before acknowledgement.
         * @param request Original admitted load. @param current Actual active session, scene and registry generation.
         * @return Detached presentation request or a typed lifecycle/identity error. Errors never authorize a gameplay release.
         */
        [[nodiscard]] Result<SaveLoadPresentation> LoadPresentation(const RuntimeSaveRequest &request, SaveRuntimeGeneration current) const;
        /** @brief Pump capture and restore only under the host's exclusive lifecycle boundary.
         * @param phase Must be CommitDeferredLifecycleChanges. @param current Actual current runtime/Scene/registry generations.
         * @param provenance Genuine current capture epoch/source evidence, required for pending Save, ignored for Load.
         * @return Success for pending/completed progress or original typed capture/restore/lifecycle error.
         * @details Wrong phase changes no state; stale generation retires pending work before any callback.
         */
        [[nodiscard]] Result<void> CommitAtSafePoint(RuntimePhase phase, SaveRuntimeGeneration current,
                                                     const RuntimeSaveCaptureProvenance &provenance = {});
        /** @brief Close admission and cancel precommit work without joining. @return Owner/reentrancy failure or success. */
        [[nodiscard]] Result<void> Retire();
        /** @brief Check detached work and any transferred aggregate owner's actual quiescence. @return Owner-thread settlement fact. */
        [[nodiscard]] bool IsSettled() const;
        /** @brief Release the one terminal settled record. @return Success or typed busy/lifecycle error. */
        [[nodiscard]] Result<void> Acknowledge();

    private:
        RuntimeSaveSession(JobSystem &jobs, SaveCaptureBarrier &barrier, SaveParticipantRegistrySnapshot participants,
                           SaveRuntimeGeneration generation, RuntimeSaveCaptureLimits limits, JobResource workerLane,
                           std::shared_ptr<SaveSafePointCoordinator> safePoints) noexcept;
        [[nodiscard]] Result<void> ValidateOwner() const;
        [[nodiscard]] Result<std::shared_ptr<RuntimeSaveSessionDetail::Work>> Admit(SaveOperationDescriptor operation);
        [[nodiscard]] Result<void> Dispatch(const std::shared_ptr<RuntimeSaveSessionDetail::Work> &work);
        /** @brief Starts quiescence once for this exact admitted producer, after selected owner preparation is ready. */
        [[nodiscard]] Result<void> RequestCaptureBarrier(RuntimeSaveSessionDetail::Work &);
        /** @brief Capture under the owner transition fence, then dispatch the admitted save work. */
        [[nodiscard]] Result<void> CaptureAndDispatch(const RuntimeSaveCaptureProvenance &provenance);
        [[nodiscard]] Result<void> Pump(const RuntimeSaveCaptureProvenance &provenance);
        [[nodiscard]] Result<bool> PrepareCaptureOwner(const std::shared_ptr<RuntimeSaveSessionDetail::Work> &,
                                                       const RuntimeSaveCaptureProvenance &);
        [[nodiscard]] bool SettleCapturePreparationRetirement(const std::shared_ptr<RuntimeSaveSessionDetail::Work> &);
        [[nodiscard]] Result<bool> RejectCapturePreparation(const std::shared_ptr<RuntimeSaveSessionDetail::Work> &, Error);
        [[nodiscard]] Result<bool> ValidateCapturePreparation(const std::shared_ptr<RuntimeSaveSessionDetail::Work> &,
                                                              const RuntimeSaveCapturePreparationEvidence &,
                                                              const RuntimeSaveCaptureProvenance &);
        /** @brief Retire beneath an already held owner transition fence, including stale safe-point admission. */
        [[nodiscard]] Result<void> RetireInternal();
        void ReleaseBarrier() noexcept;
        JobSystem &jobs_;
        SaveCaptureBarrier &barrier_;
        SaveParticipantRegistrySnapshot participants_;
        SaveRuntimeGeneration generation_;
        RuntimeSaveCaptureLimits limits_;
        JobResource workerLane_;
        std::shared_ptr<SaveSafePointCoordinator> safePoints_;
        std::shared_ptr<RuntimeSaveSessionDetail::Work> work_;
        std::thread::id owner_;
        bool closed_{};
        mutable bool mutating_{};
        bool barrierPending_{};
        std::shared_ptr<IRuntimeSaveCapturePreparation> capturePreparation_; /**< Owner-only; NEVER copied into worker Work. */
        std::optional<RuntimeSaveCaptureProvenance> capturePreparedFor_;
        bool preparingCapture_{};
        bool retireAfterCapturePreparation_{};
        std::shared_ptr<IRuntimeNetworkSaveHost> network_;
        NetworkSaveCheckpoint checkpoint_{};
    };
}  // namespace Horo::Runtime
