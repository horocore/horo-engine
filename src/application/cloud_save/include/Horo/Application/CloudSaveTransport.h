#pragma once

/**
 * @file CloudSaveTransport.h
 * @brief Host-only bridge between Save coordinator intents and opaque cloud transport.
 */

#include "Horo/Application/CloudSaveUpload.h"
#include "Horo/Foundation/OperationId.h"
#include "Horo/PlatformServices/PlatformServicesFrontend.h"
#include "Horo/Runtime/Save/SaveCloudRevisionMetadata.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>

namespace Horo::Application {
    /** @brief Advisory estimate. Missing facts cannot be interpreted as available space. */
    enum class CloudSaveQuotaEstimate : std::uint8_t {
        Unknown,
        Insufficient,
        Fits
    };

    /** @brief Sign-out summary for the old profile only. Unknown evidence requires review just like a known conflict. */
    struct CloudSaveSessionExit final {
        std::optional<std::size_t> unresolvedConflicts;

        /** @brief Checks whether the host must revisit old state before any destructive choice. @return True if unresolved. */
        [[nodiscard]] bool RequiresReview() const noexcept {
            return !unresolvedConflicts || *unresolvedConflicts != 0;
        }
    };

    /** @brief Move-only admission keeping the frontend handle and its issuing Save context inseparable. */
    template <typename T> class CloudSaveRequest final {
    public:
        /** @brief Returns the original Save operation correlation identity. */
        [[nodiscard]] OperationId Operation() const noexcept {
            return operation_;
        }

        /** @brief Returns the frontend-issued cancellation and observation handle. */
        [[nodiscard]] const PlatformServices::PlatformRequestHandle<T> &Handle() const noexcept {
            return handle_;
        }

    private:
        friend class CloudSaveTransport;

        CloudSaveRequest(OperationId operation, PlatformServices::PlatformRequestHandle<T> handle, Sha256Digest partition,
                         std::uint64_t bindingRevision, PlatformServices::PlatformSubjectHandle subject,
                         std::weak_ptr<const void> session) noexcept
            : operation_(operation), handle_(std::move(handle)), partition_(partition), bindingRevision_(bindingRevision),
              subject_(subject), session_(std::move(session)) {}

        OperationId operation_;
        PlatformServices::PlatformRequestHandle<T> handle_;
        Sha256Digest partition_;
        std::uint64_t bindingRevision_;
        PlatformServices::PlatformSubjectHandle subject_;
        std::weak_ptr<const void> session_;
    };

    /** @brief An exact cloud selection or an inspection-only read of the current remote head. */
    class CloudSaveDownload final {
    public:
        /** @brief Returns the correlation and observation identity for the owning Save operation. */
        [[nodiscard]] const CloudSaveRequest<PlatformServices::CloudBlobReadResult> &Request() const noexcept {
            return admission_;
        }

    private:
        friend class CloudSaveTransport;
        CloudSaveDownload(Runtime::SaveGameSlotId slot, std::optional<PlatformServices::ProviderObjectRevision> revision,
                          PlatformServices::CloudBlobReadRequest read, CloudSaveRequest<PlatformServices::CloudBlobReadResult> admission);
        Runtime::SaveGameSlotId slot_;
        std::optional<PlatformServices::ProviderObjectRevision> revision_;
        PlatformServices::CloudBlobReadRequest read_;
        CloudSaveRequest<PlatformServices::CloudBlobReadResult> admission_;
    };

    /** @brief An absent destination slot and its host-authorized archive source. */
    struct CloudSaveImportTarget final {
        Runtime::SaveSlotLifecycleTarget destination;
        std::size_t sourceScope; /**< Index of a host-owned import policy entry. */
        Runtime::SaveSlotDisplayMetadata display;
    };

    /** @brief Bounded, private retention grant for rejected complete downloads in one account partition.
     * @details Host policy fixes these bounds for the lifetime of the dedicated storage root.
     * When full, existing evidence is retained until its host storage owner retires it.
     */
    struct CloudSaveQuarantinePolicy final {
        const ImmutableFileStorage &storage;
        std::size_t maximumArchiveBytes{};
        std::size_t maximumEntries{};
    };

    /** @brief Recovery storage and import authority granted for explicit KeepBoth decisions.
     * @details The host owns the storage root and fixes both retention limits for its lifetime.
     * Entries are never automatically evicted. Labels are advisory and never used as identities.
     */
    struct CloudSaveConflictPolicy final {
        const ImmutableFileStorage &storage;
        std::size_t maximumArchiveBytes{};
        std::size_t maximumEntries{};
        std::size_t sourceScope{}; /**< Index of the authorized import source in the lifecycle policy. */
        Runtime::SaveSlotDisplayMetadata display;
    };

    /** @brief The only actions available to host policy and manual confirmation. Each selects complete publications. */
    enum class CloudSaveConflictChoice : std::uint8_t {
        Defer,
        KeepBoth,
        KeepLocal,
        KeepRemote
    };

    /** @brief MostRecent uses only verified causal ancestry. Device/provider clocks are never assumed comparable. */
    enum class CloudSaveConflictStrategy : std::uint8_t {
        Manual,
        Project,
        PreferLocal,
        PreferCloud,
        MostRecent
    };

    /** @brief Exact reviewed pair. Provider revision, account authority and archive bytes stay private to the adapter. */
    class CloudSaveConflictReview final {
    public:
        /** @brief Returns the bounded display-safe comparison for the host's decision. */
        [[nodiscard]] const Runtime::SaveCloudConflictSnapshot &Comparison() const noexcept {
            return comparison_;
        }

    private:
        friend class CloudSaveTransport;

        CloudSaveConflictReview(Runtime::SaveCloudConflictSnapshot comparison, Runtime::SaveSlotLifecycleTarget local,
                                Runtime::SaveCloudRevisionSnapshot expected, PlatformServices::PlatformSubjectHandle subject,
                                PlatformServices::ProviderObjectRevision revision, Sha256Digest payload)
            : comparison_(comparison), local_(local), expected_(std::move(expected)), subject_(subject), revision_(std::move(revision)),
              payload_(payload) {}

        Runtime::SaveCloudConflictSnapshot comparison_;
        Runtime::SaveSlotLifecycleTarget local_;
        Runtime::SaveCloudRevisionSnapshot expected_;
        PlatformServices::PlatformSubjectHandle subject_;
        PlatformServices::ProviderObjectRevision revision_;
        Sha256Digest payload_;
    };

    /** @brief Manual confirmation binds the user's whole-generation choice to the snapshot they reviewed. */
    struct CloudSaveManualConfirmation final {
        CloudSaveConflictReview reviewed;
        CloudSaveConflictChoice choice{CloudSaveConflictChoice::Defer};
    };

    /** @brief Project policy may choose a whole generation or preserve/defer. It receives no record merge API. */
    struct CloudSaveProjectDecision final {
        CloudSaveConflictReview reviewed;
        CloudSaveConflictChoice choice{CloudSaveConflictChoice::Defer};
    };

    /** @brief Automatic policy cannot assert a manual confirmation or a project choice. */
    struct CloudSaveAutomaticDecision final {
        CloudSaveConflictReview reviewed;
        CloudSaveConflictStrategy strategy{CloudSaveConflictStrategy::MostRecent};
    };

    /** @brief A typed selection and its exact original consent. */
    using CloudSaveConflictCommand = std::variant<CloudSaveManualConfirmation, CloudSaveProjectDecision, CloudSaveAutomaticDecision>;

    /** @brief A decision bound to the exact fresh read issued after the owner selected a strategy. */
    class CloudSaveConflictTransaction final {
    public:
        /** @brief Returns the fresh request for cancellation and owner-lane completion delivery. */
        [[nodiscard]] const CloudSaveRequest<PlatformServices::CloudBlobReadResult> &Request() const noexcept {
            return download_.Request();
        }

    private:
        friend class CloudSaveTransport;

        CloudSaveConflictTransaction(CloudSaveConflictReview review, CloudSaveConflictStrategy strategy, CloudSaveConflictChoice choice,
                                     CloudSaveDownload download)
            : review_(std::move(review)), strategy_(strategy), choice_(choice), download_(std::move(download)) {}

        CloudSaveConflictReview review_;
        CloudSaveConflictStrategy strategy_;
        CloudSaveConflictChoice choice_;
        CloudSaveDownload download_;
    };

    /** @brief Whether the decision changed an authoritative head, created a copy or deliberately left work unresolved. */
    enum class CloudSaveConflictOutcome : std::uint8_t {
        Deferred,
        IncomparableHistory,
        AlreadyIdentical,
        BothPreserved,
        PreferredCopyUnresolved, /**< A divergent replacement requires separate authority. Neither original was overwritten. */
        LocalUploadPending,      /**< The selected local descendant still requires a conditional upload. */
        RemoteApplied,
        EquivalentGameplayUnresolved /**< Equal canonical state. Independent publications remain unsynchronized. */
    };

    /** @brief Causal result; an independent copy never implies that the original replicas are synchronized. */
    struct CloudSaveConflictResult final {
        CloudSaveConflictStrategy strategy;
        CloudSaveConflictChoice choice;
        Runtime::SaveCloudHeadRelation relation;
        CloudSaveConflictOutcome outcome;
        std::optional<Runtime::SaveGameSlotId> preferred;
        std::optional<Runtime::SaveSlotLifecycleResult> publication;
    };

    /** @brief A bounded read admitted for one immutable, uncertain upload intent. */
    class CloudSaveUploadProbe final {
    public:
        /** @brief Returns correlation and observation identity for the application owner. */
        [[nodiscard]] const CloudSaveRequest<PlatformServices::CloudBlobReadResult> &Request() const noexcept {
            return request_;
        }

    private:
        friend class CloudSaveTransport;
        CloudSaveUploadProbe(CloudSaveDurableMutation mutation, std::uint64_t maximumBytes,
                             CloudSaveRequest<PlatformServices::CloudBlobReadResult> request);

        CloudSaveDurableMutation mutation_;
        std::uint64_t maximumBytes_;
        CloudSaveRequest<PlatformServices::CloudBlobReadResult> request_;
    };

    /** @brief A published upload confirmation or the exact restaged intent and bytes for a conditional retry. */
    struct CloudSaveUploadRecovery final {
        std::optional<StagedCloudSaveUpload> retry; /**< Empty after durable local confirmation. */
    };

    /**
     * @brief Translates typed intents from one authenticated client-profile partition.
     * @details The application owner keeps the frontend alive and serialized on its owning thread. The transport owns no catalog,
     * archive files, callbacks, retry policy or durable journal. Remote outcomes never directly change local Save state.
     */
    class CloudSaveTransport final {
    public:
        /**
         * @brief Binds a validated host-issued account scope and current provider subject.
         * @param frontend Live platform frontend. It must outlive the returned transport.
         * @param scope Private save scope authenticated by the application owner.
         * @param subject Live capability for that same authenticated provider account.
         * @param access Exact local profile binding captured by the application owner.
         * @return A transport with its stable partition prefix, or a typed validation error.
         */
        [[nodiscard]] static Result<CloudSaveTransport> Create(PlatformServices::PlatformServicesFrontend &frontend,
                                                               const Runtime::SaveCloudMetadataScope &scope,
                                                               PlatformServices::PlatformSubjectHandle subject,
                                                               const Runtime::SaveNamespaceAccessRequest &access);

        CloudSaveTransport(const CloudSaveTransport &) = delete;
        CloudSaveTransport &operator=(const CloudSaveTransport &) = delete;
        CloudSaveTransport(CloudSaveTransport &&) noexcept = default;
        CloudSaveTransport &operator=(CloudSaveTransport &&) noexcept = default;

        /** @brief Detaches this binding on the serialized owner lane before switching profiles or signing out.
         * @param access Outgoing local binding captured with the catalog.
         * @param current Latest paired catalog under that binding, if available.
         * @return Conflict summary. Missing or foreign evidence never prevents detachment or asserts a clean exit.
         * @details No storage is changed. The host retains responsibility for settling provider operations already issued.
         */
        [[nodiscard]] CloudSaveSessionExit CloseSession(const Runtime::SaveNamespaceAccessRequest &access,
                                                        const Runtime::SaveCloudRevisionSnapshot *current = nullptr) noexcept;

        /** @brief Validates an explicit host-approved offline partition after detachment without inheriting cloud access.
         * @param approved Host-selected local-only profile and fresh revision.
         * @param binding Newly published active local binding.
         * @return Success only for a separate installation-local user in the same product and environment.
         */
        [[nodiscard]] Result<void> ValidateLocalContinuation(const Runtime::SaveNamespaceAccessRequest &approved,
                                                             const Runtime::SaveNamespaceBindingSnapshot &binding) const;

        /** @brief Requests advisory usage for this exact writable account.
         * @param operation Owning operation. @return Quota handle or typed capability rejection.
         */
        [[nodiscard]] Result<CloudSaveRequest<PlatformServices::CloudQuotaObservation>> QueryQuota(OperationId operation) const;

        /** @brief Estimates whether the observed namespace can admit one complete conditional upload.
         * @param request Quota request. @param completion Observation delivered by its owner.
         * @param capability Mutation facts from the same provider activation.
         * @param upload Exact durable create or replacement.
         * @return Advisory estimate or typed validation failure. Only provider commit evidence confirms a write.
         */
        [[nodiscard]] Result<CloudSaveQuotaEstimate> PreflightUpload(
            const CloudSaveRequest<PlatformServices::CloudQuotaObservation> &request,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudQuotaObservation> &completion,
            const PlatformServices::CloudMutationCapability &capability, const CloudSaveDurableMutation &upload) const;

        /** @brief Lists only the authenticated Save partition.
         * @param operation Owning Save operation ID. @param pageSize Bounded number of results. @param cursor Optional continuation.
         * @return An admitted cloud request correlated to the Save owner, or a typed failure.
         */
        [[nodiscard]] Result<CloudSaveRequest<PlatformServices::CloudObjectPage>> List(
            OperationId operation, std::uint32_t pageSize, std::optional<PlatformServices::CloudListCursor> cursor = {}) const;

        /** @brief Reads a complete, bounded object into opaque owned bytes.
         * @param operation Owning Save operation ID. @param slot Logical slot. @param maximumBytes Exact caller-imposed read bound.
         * @return An admitted read correlated to the Save owner, or a typed failure.
         */
        [[nodiscard]] Result<CloudSaveRequest<PlatformServices::CloudBlobReadResult>> Read(OperationId operation,
                                                                                           Runtime::SaveGameSlotId slot,
                                                                                           std::uint64_t maximumBytes) const;

        /** @brief Starts a bounded read for an explicitly selected remote revision.
         * @param operation Owning Save operation. @param slot Remote logical slot.
         * @param revision Exact selected remote revision. @param maximumBytes Caller-imposed complete read bound.
         * @return A download retaining the selection and exact request, or a typed admission failure.
         */
        [[nodiscard]] Result<CloudSaveDownload> DownloadRevision(OperationId operation, Runtime::SaveGameSlotId slot,
                                                                 PlatformServices::ProviderObjectRevision revision,
                                                                 std::uint64_t maximumBytes) const;

        /** @brief Refreshes the exact slot's current remote head after contention.
         * @param operation Owning Save operation. @param slot Remote logical slot.
         * @param maximumBytes Caller-imposed complete read bound.
         * @return An inspection-only download. Applying it requires selecting the observed revision in a new operation.
         */
        [[nodiscard]] Result<CloudSaveDownload> RefreshForInspection(OperationId operation, Runtime::SaveGameSlotId slot,
                                                                     std::uint64_t maximumBytes) const;

        /** @brief Validates the received archive and durably imports it into a distinct absent slot.
         * @param lifecycle Local catalog authority. @param download Admitted remote selection.
         * @param completion Terminal observation of that exact read. @param target Approved destination and source scope.
         * @param cancellation Observed until local manifest publication.
         * @param quarantine Optional host grant for retaining rejected archive evidence.
         * @return Normal local import result or a typed rejection. The caller retains immutable received evidence.
         * @details Runs on the serialized storage lane under the live frontend binding.
         */
        [[nodiscard]] Result<Runtime::SaveSlotLifecycleResult> ImportDownload(
            Runtime::SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudBlobReadResult> &completion,
            const CloudSaveImportTarget &target, const CancellationToken &cancellation = {},
            const CloudSaveQuarantinePolicy *quarantine = nullptr) const;

        /** @brief Captures both verified heads and the exact local and provider consent.
         * @param lifecycle Local catalog authority. @param download Inspection or exact read.
         * @param completion Its authenticated terminal result. @param target Selected local generation.
         * @param expected Paired catalog and provider evidence. @param cancellation Cooperative stop.
         * @return Immutable review or typed rejection. Identity violations cannot enter a resolution transaction.
         */
        [[nodiscard]] Result<CloudSaveConflictReview> ReviewConflict(
            Runtime::SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudBlobReadResult> &completion,
            const Runtime::SaveSlotLifecycleTarget &target, const Runtime::SaveCloudRevisionSnapshot &expected,
            const CancellationToken &cancellation = {}) const;

        /** @brief Starts an exact remote revision recheck after a typed decision.
         * @param operation Owning operation. @param command Reviewed pair and explicit policy or manual confirmation.
         * @param maximumBytes Complete read bound. @return Pending transaction or typed refusal.
         */
        [[nodiscard]] Result<CloudSaveConflictTransaction> BeginResolution(OperationId operation, const CloudSaveConflictCommand &command,
                                                                           std::uint64_t maximumBytes) const;

        /** @brief Revalidates consent and commits only through the ordinary Save lifecycle on its serialized storage lane.
         * @param lifecycle Local authority. @param transaction Pending reviewed transaction.
         * @param completion Fresh recheck result. @param policy Bounded evidence storage and import grant.
         * @param cancellation Cooperative stop before publication.
         * @return Explicit disposition, or a stale/validation/storage error. Divergence never grants overwrite authority.
         */
        [[nodiscard]] Result<CloudSaveConflictResult> ResolveConflict(
            Runtime::SaveSlotLifecycle &lifecycle, const CloudSaveConflictTransaction &transaction,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudBlobReadResult> &completion,
            const CloudSaveConflictPolicy &policy, const CancellationToken &cancellation = {}) const;

        /** @brief Keeps a conflicting remote publication as a distinct, locally finalized slot.
         * @param lifecycle Local storage authority. @param download Explicitly selected remote revision.
         * @param completion Exact terminal observation. @param target Selected local slot and generation.
         * @param expected Current paired catalog and cloud evidence. @param policy Bounded retention and import grant.
         * @param cancellation Cooperative stop until the local publication gate.
         * @return Newly imported or reverified existing copy, or a typed rejection without replacing either head.
         * @details Runs on the serialized coordinator storage lane. The original remote bytes and provenance
         * are retained before import and remain recoverable on failure. Retry with a freshly selected catalog.
         */
        [[nodiscard]] Result<Runtime::SaveSlotLifecycleResult> KeepBothDownload(
            Runtime::SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudBlobReadResult> &completion,
            const Runtime::SaveSlotLifecycleTarget &target, const Runtime::SaveCloudRevisionSnapshot &expected,
            const CloudSaveConflictPolicy &policy, const CancellationToken &cancellation = {}) const;

        /** @brief Applies a verified descendant to the same logical slot without rewriting its archive.
         * @param lifecycle Local publication authority. @param download Admitted remote selection.
         * @param completion Terminal observation of that exact read. @param target Existing local slot consent.
         * @param expected Exact catalog and cloud evidence captured before transfer.
         * @param cancellation Observed until local manifest publication.
         * @param quarantine Optional host grant for retaining rejected archive evidence.
         * @param ancestors Complete intermediate archives, nearest the remote head first.
         * @return Durable local result or typed rejection. Runs on the serialized storage lane.
         */
        [[nodiscard]] Result<Runtime::SaveSlotLifecycleResult> ApplyDownload(
            Runtime::SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudBlobReadResult> &completion,
            const Runtime::SaveSlotLifecycleTarget &target, const Runtime::SaveCloudRevisionSnapshot &expected,
            const CancellationToken &cancellation = {}, const CloudSaveQuarantinePolicy *quarantine = nullptr,
            std::span<const Runtime::ImmutableSaveArchive> ancestors = {}) const;

        /** @brief Produces a display-safe comparison from an exact authenticated download.
         * @param lifecycle Local catalog authority. @param download Admitted remote selection.
         * @param completion Terminal observation of that read. @param target Existing local slot consent.
         * @param expected Exact catalog and cloud evidence captured before transfer.
         * @param cancellation Observed before and after archive verification.
         * @param ancestors Complete intermediate archives, nearest the remote head first.
         * @return A bounded read-only comparison or a typed rejection.
         */
        [[nodiscard]] Result<Runtime::SaveCloudConflictSnapshot> InspectDownload(
            Runtime::SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudBlobReadResult> &completion,
            const Runtime::SaveSlotLifecycleTarget &target, const Runtime::SaveCloudRevisionSnapshot &expected,
            const CancellationToken &cancellation = {}, std::span<const Runtime::ImmutableSaveArchive> ancestors = {}) const;

        /** @brief Dispatches an exact durable mutation after checking its binding and payload.
         * @param operation Owning Save operation ID.
         * @param mutation Validated proof from the current binding's durable journal.
         * @param bytes Finalized archive bytes for upload. Deletion requires no payload.
         * @return An admitted mutation correlated to the Save owner, or a typed failure.
         */
        [[nodiscard]] Result<CloudSaveRequest<PlatformServices::CloudMutationResult>> DispatchMutation(
            OperationId operation, const CloudSaveDurableMutation &mutation,
            std::optional<PlatformServices::CloudBlobOwnedBytes> bytes = {}) const;

        /**
         * @brief Routes a deferred terminal observation to its owning Save operation.
         * @tparam T Cloud list, complete read or mutation result.
         * @param request Original admission returned by this transport.
         * @param observer Owner callback receiving operation correlation and the typed terminal snapshot while bound.
         * @param detached Optional original owner callback receiving only operation identity if the session has ended.
         * @details On dispatch exactly one branch is selected. Keep the token and frontend alive through deferred delivery.
         * @return A suppression token retained by the owner or a typed registration failure.
         */
        template <typename T>
        [[nodiscard]] Result<PlatformServices::PlatformRequestSubscription> OnComplete(
            const CloudSaveRequest<T> &request,
            std::type_identity_t<std::function<void(OperationId, const PlatformServices::PlatformRequestSnapshot<T> &)>> observer,
            std::function<void(OperationId)> detached = {}) const {
            using Response = Result<PlatformServices::PlatformRequestSubscription>;
            if (!observer)
                return Response::Failure(MakeError(Runtime::SaveErrors::OperationInvalid));
            if (const auto *error = RequestBindingError(request))
                return Response::Failure(MakeError(*error));
            return frontend_->OnCloudComplete(request.Handle(),
                                              [operation = request.Operation(), session = request.session_, observer = std::move(observer),
                                               detached = std::move(detached)](const auto &snapshot) {
                if (!session.expired())
                    observer(operation, snapshot);
                else if (detached)
                    detached(operation);
            });
        }

        /** @brief Prepares a sidecar candidate from exact provider commit evidence.
         * @param mutation Original durable upload. @param completion Provider's complete commit result.
         * @param current Current validated catalog pair under the owner's binding lease.
         * @return Candidate for conditional publication, the unchanged pair for an identical confirmation, or a typed rejection.
         * @details The coordinator still owns durable publication against this exact current pair.
         */
        [[nodiscard]] Result<Runtime::SaveCloudRevisionSnapshot> ConfirmUpload(const CloudSaveDurableMutation &mutation,
                                                                               const PlatformServices::CloudMutationResult &completion,
                                                                               const Runtime::SaveCloudRevisionSnapshot &current) const;

        /** @brief Confirms an upload through the durable local catalog transaction.
         * @param lifecycle Local catalog authority. @param access Exact bound namespace revision.
         * @param mutation Original durable upload. @param request Exact admitted mutation request.
         * @param completion Terminal observation from that request's issuing store.
         * @return Durable success, stale selection or account, or typed I/O failure.
         * @details Runs on the serialized coordinator's storage lane, with the frontend binding retained until the call finishes.
         */
        [[nodiscard]] Result<void> PublishUploadConfirmation(
            Runtime::SaveSlotLifecycle &lifecycle, const Runtime::SaveNamespaceAccessRequest &access,
            const CloudSaveDurableMutation &mutation, const CloudSaveRequest<PlatformServices::CloudMutationResult> &request,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudMutationResult> &completion) const;

        /** @brief Reads the exact key of an upload whose provider commit may have begun.
         * @param operation Owning Save operation. @param mutation Original durable upload.
         * @return A probe retaining the immutable intent and this read's correlation, or a typed admission failure.
         */
        [[nodiscard]] Result<CloudSaveUploadProbe> ProbeUpload(OperationId operation, const CloudSaveDurableMutation &mutation) const;

        /** @brief Recovers an uncertain upload from the probe's correlated terminal observation.
         * @param lifecycle Local catalog authority. @param access Exact bound namespace revision.
         * @param probe Admitted read and original durable intent. @param completion Observation from that exact request.
         * @param cancellation Cooperative stop while restaging the original archive.
         * @return Durable confirmation, exact restaged retry for the original conditional mutation, or typed failure.
         * @details Runs on the serialized storage lane while the authenticated frontend binding remains valid.
         * Dispatch of a restaged retry remains on the frontend owner lane and uses the retained immutable bytes.
         */
        [[nodiscard]] Result<CloudSaveUploadRecovery> ReconcileUpload(
            Runtime::SaveSlotLifecycle &lifecycle, const Runtime::SaveNamespaceAccessRequest &access, const CloudSaveUploadProbe &probe,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudBlobReadResult> &completion,
            const CancellationToken &cancellation = {}) const;

    private:
        friend class CloudSaveMutationJournal;
        friend class CloudSaveReplayQueue;
        /** @brief Binds a successful frontend submission to its immutable Save operation context. */
        template <typename T, typename Submit> [[nodiscard]] Result<CloudSaveRequest<T>> Admit(OperationId operation, Submit submit) const;

        /** @brief Checks local and remote ownership before handling any result, including failures without a payload. */
        template <typename T>
        [[nodiscard]] const ErrorCodeDescriptor *RequestBindingError(const CloudSaveRequest<T> &request) const noexcept {
            if (request.bindingRevision_ != bindingRevision_ || request.partition_ != journalPartition_)
                return &Runtime::SaveErrors::NamespaceStale;
            if (!session_ || request.session_.lock() != session_ || request.subject_ != subject_)
                return &PlatformServices::RequestErrors::Stale;
            return nullptr;
        }

        /** @brief Derives the versioned opaque key for one typed slot inside this authenticated partition. */
        [[nodiscard]] Result<PlatformServices::CloudSaveObjectKey> Key(Runtime::SaveGameSlotId slot) const;
        /** @brief Checks that a selected revision is still attributed to this exact account binding. */
        [[nodiscard]] const ErrorCodeDescriptor *DownloadBindingError(const CloudSaveDownload &download) const noexcept;
        /** @brief Admits a bounded read with optional exact-revision consent. */
        [[nodiscard]] Result<CloudSaveDownload> BeginDownload(OperationId operation, Runtime::SaveGameSlotId slot,
                                                              std::optional<PlatformServices::ProviderObjectRevision> revision,
                                                              std::uint64_t maximumBytes) const;
        /** @brief Retains and imports a branch after this exact completion has passed inspection. */
        [[nodiscard]] Result<Runtime::SaveSlotLifecycleResult> PreserveDownload(
            Runtime::SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudBlobReadResult> &completion,
            const Runtime::SaveSlotLifecycleTarget &target, const Runtime::SaveCloudRevisionSnapshot &expected,
            const Runtime::SaveCloudConflictSnapshot &conflict, const CloudSaveConflictPolicy &policy,
            const CancellationToken &cancellation) const;
        /** @brief Fences same-slot download work to the selected local profile and cloud scope. */
        [[nodiscard]] const ErrorCodeDescriptor *DownloadTargetError(const CloudSaveDownload &download,
                                                                     const Runtime::SaveSlotLifecycleTarget &target,
                                                                     const Runtime::SaveCloudRevisionSnapshot &expected) const noexcept;
        /** @brief Checks the exact local profile binding captured by this transport. */
        [[nodiscard]] bool OwnsAccess(const Runtime::SaveNamespaceAccessRequest &access) const noexcept;
        /** @brief Requires an intent proof loaded or stored under the current local binding. */
        [[nodiscard]] bool OwnsMutation(const CloudSaveDurableMutation &mutation) const noexcept;
        /** @brief Requires exact successful conditional deletion evidence. Absence alone is never confirmation. */
        [[nodiscard]] Result<void> CheckDeletion(
            const CloudSaveDurableMutation &mutation, const CloudSaveRequest<PlatformServices::CloudMutationResult> &request,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudMutationResult> &completion) const;
        /** @brief Publishes commit evidence after its originating request has been authenticated. */
        [[nodiscard]] Result<void> PublishUploadEvidence(Runtime::SaveSlotLifecycle &lifecycle,
                                                         const Runtime::SaveNamespaceAccessRequest &access,
                                                         const CloudSaveDurableMutation &mutation,
                                                         const PlatformServices::CloudMutationResult &completion) const;

        /** @brief Validates the exact selected local generation in the current binding. */
        [[nodiscard]] const Runtime::SaveCloudGenerationRecord *FindUploadSelection(
            const CloudSaveDurableMutation &mutation, const Runtime::SaveCloudRevisionSnapshot &current) const;

        /** @brief Classifies a correlated read as a proven commit, a possible retry, or a failure. */
        [[nodiscard]] Result<std::optional<PlatformServices::CloudMutationResult>> ObserveUpload(
            const CloudSaveUploadProbe &probe,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudBlobReadResult> &completion) const;

        CloudSaveTransport(const PlatformServices::PlatformServicesFrontend &frontend, PlatformServices::PlatformSubjectHandle subject,
                           PlatformServices::CloudSaveObjectPrefix prefix, Sha256Digest journalPartition,
                           Runtime::SaveCloudMetadataScope scope, std::uint64_t bindingRevision);

        // Each live transport is the sole strong owner. Even identical account and revision tuples cannot revive old requests.
        struct SessionLifetime final {};

        std::shared_ptr<const SessionLifetime> session_{std::make_shared<SessionLifetime>()};
        const PlatformServices::PlatformServicesFrontend *frontend_;
        PlatformServices::PlatformSubjectHandle subject_;
        PlatformServices::CloudSaveObjectPrefix prefix_;
        Sha256Digest journalPartition_;
        Runtime::SaveCloudMetadataScope scope_;
        std::uint64_t bindingRevision_;
    };
}  // namespace Horo::Application
