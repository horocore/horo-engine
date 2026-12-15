#include "Horo/Application/CloudSaveTransport.h"

#include "Horo/Runtime/Save/SaveSlotRecovery.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace Horo::Application {
    namespace {
        using namespace PlatformServices;

        /** @brief Tags the durable partition encoding independently from the slot suffix. */
        constexpr std::string_view partitionDomain = "horo.cloud-save.partition.v1";
        constexpr std::string_view slotDomain = "horo.cloud-save.slot.v1";
        constexpr std::string_view journalDomain = "horo.cloud-save.journal.v1";

        /** @brief Hashes portable partition identities while excluding the installation-local user ID. */
        Sha256Digest HashPartition(const Runtime::SaveCloudMetadataScope &scope, const Runtime::GameProfileId &profile) {
            const std::array<std::span<const std::byte>, 6> parts{std::as_bytes(std::span{partitionDomain}),
                                                                  std::as_bytes(std::span{scope.localNamespace.product.Bytes()}),
                                                                  std::as_bytes(std::span{scope.localNamespace.environment.Bytes()}),
                                                                  std::as_bytes(std::span{profile.Bytes()}),
                                                                  std::as_bytes(std::span{scope.provider.Bytes()}),
                                                                  std::as_bytes(std::span{scope.account.Bytes()})};
            return ComputeSha256Fragments(parts);
        }

        /** @brief Separates durable local ownership from portable remote addressing. */
        Sha256Digest HashJournalPartition(const Runtime::CanonicalSaveNamespaceKey &local, const Sha256Digest &remote) {
            const std::array<std::span<const std::byte>, 3> parts{std::as_bytes(std::span{journalDomain}), local.Bytes(),
                                                                  std::as_bytes(std::span{remote.bytes})};
            return ComputeSha256Fragments(parts);
        }

        /** @brief Projects a durable Save mutation UUID onto the exact opaque transfer bytes. */
        CloudMutationId MutationId(const Runtime::SaveCloudMutationId &mutation) {
            CloudMutationId result;
            std::ranges::copy(std::as_bytes(std::span{mutation.Bytes()}), result.bytes.begin());
            return result;
        }

        /** @brief Checks exact session, object and bytes before accepting a commit for Save. */
        Result<void> CheckUploadCompletion(const CloudMutationResult &result, const CloudSaveMutationIntent &intent,
                                           const PlatformSubjectHandle &subject, const CloudSaveObjectKey &key) {
            if (result.subject != subject || result.sessionGeneration != subject.SessionGeneration() || result.key != key ||
                result.mutation != MutationId(intent.mutation))
                return Result<void>::Failure(MakeError(CloudObjectErrors::StaleSession));
            const auto &head = result.committedObject;
            if (!head || head->key != key || !head->revision.IsValid() || head->sizeBytes != intent.upload->size ||
                head->transportDigest != intent.upload->digest || head->revision == intent.revision)
                return Result<void>::Failure(MakeError(CloudObjectErrors::InvalidProviderResponse));
            return Result<void>::Success();
        }

        /** @brief Requires the sidecar to retain the exact revision precondition used on the wire. */
        bool MatchesPrecondition(const std::optional<Runtime::SaveCloudObjectRef> &previous, const CloudSaveObjectKey &key,
                                 const std::optional<ProviderObjectRevision> &expected) {
            if (!previous)
                return !expected;
            if (!std::ranges::equal(previous->key, key.Bytes()) || previous->revision.has_value() != expected.has_value())
                return false;
            return !expected || std::ranges::equal(*previous->revision, expected->Bytes());
        }

        /** @brief Checks whether the selected local record can still apply the original remote precondition. */
        bool CanApplyUpload(const Runtime::SaveCloudGenerationRecord &selected, const CloudSaveObjectKey &key,
                            const std::optional<ProviderObjectRevision> &expected) {
            using enum Runtime::SaveCloudGenerationState;
            return selected.state != Deleted && selected.state != Conflicted && selected.state != Downloading &&
                   MatchesPrecondition(selected.object, key, expected);
        }

        /** @brief Restages immutable archive bytes only when the exact original intent can still describe them. */
        Result<StagedCloudSaveUpload> RestageUpload(Runtime::SaveSlotLifecycle &lifecycle, const Runtime::SaveSlotLifecycleTarget &target,
                                                    const CloudSaveDurableMutation &mutation, const std::uint64_t maximumBytes,
                                                    const CancellationToken &cancellation) {
            using Response = Result<StagedCloudSaveUpload>;
            const auto exported = lifecycle.ExportVerified(target, static_cast<std::size_t>(maximumBytes), cancellation);
            if (exported.HasError())
                return Response::Failure(exported.ErrorValue());
            const auto &intent = mutation.Intent();
            const auto &archive = exported.Value();
            if (archive.parent != intent.parent || archive.entry.publication.archiveContent != intent.archive)
                return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));
            const auto &bytes = *archive.archive.bytes;
            if (bytes.size() != intent.upload->size || ComputeSha256(bytes) != intent.upload->digest)
                return Response::Failure(MakeError(CloudObjectErrors::IntegrityMismatch));
            auto owned = CloudBlobOwnedBytes::Copy(bytes);
            if (owned.HasError())
                return Response::Failure(owned.ErrorValue());
            return Response::Success({.mutation = mutation, .bytes = std::move(owned).Value()});
        }

        /** @brief Requires a terminal observation from the exact admitted request. */
        template <typename T>
        Result<void> CheckTerminalObservation(const PlatformServicesFrontend &frontend, const PlatformRequestHandle<T> &handle,
                                              const PlatformRequestSnapshot<T> &completion) {
            if (!completion.terminal || !IsTerminal(completion.state))
                return Result<void>::Failure(MakeError(CloudObjectErrors::InvalidRequest));
            if (!frontend.OwnsObservation(handle, completion))
                return Result<void>::Failure(MakeError(RequestErrors::Stale));
            return Result<void>::Success();
        }

        /** @brief Checks a complete download against the exact revision and address selected by the owner. */
        Result<const CloudBlobReadResult *> CheckDownloadRead(const PlatformServicesFrontend &frontend,
                                                              const CloudSaveRequest<CloudBlobReadResult> &admission,
                                                              const PlatformRequestSnapshot<CloudBlobReadResult> &completion,
                                                              const CloudBlobReadRequest &request,
                                                              const std::optional<ProviderObjectRevision> &revision) {
            using Response = Result<const CloudBlobReadResult *>;
            if (const auto observed = CheckTerminalObservation(frontend, admission.Handle(), completion); observed.HasError())
                return Response::Failure(observed.ErrorValue());
            if (const auto *error = completion.terminal->ErrorValue())
                return Response::Failure(*error);
            const auto *read = completion.terminal->Value();
            if (!read || completion.state != PlatformRequestState::Succeeded)
                return Response::Failure(MakeError(CloudObjectErrors::InvalidProviderResponse));
            if (revision && read->head.revision != *revision)
                return Response::Failure(MakeError(CloudObjectErrors::RevisionChanged));
            if (const auto valid = ValidateCloudBlobReadCompletion(*read, request, request.subject); valid.HasError())
                return Response::Failure(valid.ErrorValue());
            return Response::Success(read);
        }

        /** @brief Copies the verified transport payload into immutable worker-owned Save staging. */
        Runtime::ImmutableSaveArchive StageDownload(const CloudBlobReadResult &read) {
            const auto bytes = read.bytes.Bytes();
            return {std::make_shared<const std::vector<std::byte>>(bytes.begin(), bytes.end())};
        }

        /** @brief Returns a stable evidence category for archive validation failures only. */
        std::optional<std::uint8_t> QuarantineCategory(const Error &error) {
            using namespace Runtime::SaveErrors;
            const auto matches = [&error](const ErrorCodeDescriptor *descriptor) {
                return error.domain.Value() == descriptor->domain.Value() && error.code.Value() == descriptor->code.Value();
            };
            const std::array invalid{&ArchiveHeaderInvalid,
                                     &ArchiveManifestInvalid,
                                     &ArchiveEnvelopeInvalid,
                                     &ArchiveContainerInvalid,
                                     &ArchiveEntryInvalid,
                                     &ArchiveDirectoryInvalid,
                                     &ArchivePayloadTruncated,
                                     &ArchiveChunkDecodeFailed,
                                     &ArchiveChunkHashMismatch,
                                     &ArchiveContentHashMismatch,
                                     &ArchiveIntegrityCoverageInvalid,
                                     &CanonicalStateHashMismatch,
                                     &ArchiveUnsafeReference,
                                     &ArchiveExtensionInvalid};
            if (std::ranges::any_of(invalid, matches))
                return 1;
            const std::array incompatible{&VersionUnsupportedNewer, &ArchiveCodecUnsupported, &ArchiveIntegrityAlgorithmUnsupported,
                                          &SignatureRequired, &SignatureDisallowed};
            if (std::ranges::any_of(incompatible, matches))
                return 2;
            return std::nullopt;
        }

        /** @brief Retains one complete rejected observation in a finite immutable account bucket. */
        Result<void> RetainRejectedDownload(const CloudBlobReadResult &read, const Sha256Digest &partition, const std::uint8_t category,
                                            const CloudSaveQuarantinePolicy &policy, const CancellationToken &cancellation) {
            const auto payload = read.bytes.Bytes();
            if (policy.maximumEntries == 0 || policy.maximumEntries > Runtime::MaximumSaveSlotRecoveryQuarantined ||
                policy.maximumArchiveBytes == 0 || policy.maximumArchiveBytes > MaximumCloudObjectPayloadBytes ||
                payload.size() > policy.maximumArchiveBytes)
                return Result<void>::Failure(MakeError(FileStorageErrors::Capacity));
            const auto key = ComputeSha256(read.head.key.Bytes());
            const auto revision = ComputeSha256(read.head.revision.Bytes());
            const auto digest = ComputeSha256(payload);
            std::vector<std::uint8_t> evidence{1, category};
            evidence.reserve(evidence.size() + key.bytes.size() + revision.bytes.size() + digest.bytes.size() + payload.size());
            evidence.insert(evidence.end(), key.bytes.begin(), key.bytes.end());
            evidence.insert(evidence.end(), revision.bytes.begin(), revision.bytes.end());
            evidence.insert(evidence.end(), digest.bytes.begin(), digest.bytes.end());
            std::ranges::transform(payload, std::back_inserter(evidence), [](std::byte byte) {
                return std::to_integer<std::uint8_t>(byte);
            });
            const std::string prefix = "quarantine/" + FormatSha256(partition).substr(std::string_view{"sha256:"}.size()) + "/";
            for (std::size_t slot = 0; slot < policy.maximumEntries; ++slot) {
                auto stored = policy.storage.Store(prefix + std::to_string(slot) + ".archive", evidence, cancellation);
                if (stored.HasValue() ||
                    !ErrorChainContains(stored.ErrorValue(), FileStorageErrors::Conflict.domain, FileStorageErrors::Conflict.code))
                    return stored;
            }
            return Result<void>::Failure(MakeError(FileStorageErrors::Capacity));
        }

        /** @brief Records archive-validation evidence while preserving both validation and storage diagnostics. */
        Result<Runtime::SaveSlotLifecycleResult> FinishDownload(Result<Runtime::SaveSlotLifecycleResult> result,
                                                                const CloudBlobReadResult &read, const Sha256Digest &partition,
                                                                const CloudSaveQuarantinePolicy *policy,
                                                                const CancellationToken &cancellation) {
            if (!policy || result.HasValue())
                return result;
            const auto &error = result.ErrorValue();
            const auto &rejection = Runtime::SaveErrors::CloudArchiveRejected;
            const auto *validation = &error;
            if (error.domain.Value() == rejection.domain.Value() && error.code.Value() == rejection.code.Value())
                validation = error.cause.Get();
            const auto category = validation ? QuarantineCategory(*validation) : std::nullopt;
            if (!category)
                return result;
            const auto retained = RetainRejectedDownload(read, partition, *category, *policy, cancellation);
            if (retained.HasValue())
                return result;
            auto storageError = retained.ErrorValue();
            if (error.cause)
                storageError = WithCause(std::move(storageError), *error.cause.Get());
            return Result<Runtime::SaveSlotLifecycleResult>::Failure(WithCause(std::move(result).ErrorValue(), std::move(storageError)));
        }
    }  // namespace

    CloudSaveDownload::CloudSaveDownload(const Runtime::SaveGameSlotId slot, std::optional<ProviderObjectRevision> revision,
                                         CloudBlobReadRequest read, CloudSaveRequest<CloudBlobReadResult> admission)
        : slot_(slot), revision_(std::move(revision)), read_(std::move(read)), admission_(std::move(admission)) {}

    CloudSaveUploadProbe::CloudSaveUploadProbe(CloudSaveDurableMutation mutation, const std::uint64_t maximumBytes,
                                               CloudSaveRequest<CloudBlobReadResult> request)
        : mutation_(std::move(mutation)), maximumBytes_(maximumBytes), request_(std::move(request)) {}

    CloudSaveTransport::CloudSaveTransport(const PlatformServicesFrontend &frontend, const PlatformSubjectHandle subject,
                                           CloudSaveObjectPrefix prefix, const Sha256Digest journalPartition,
                                           const Runtime::SaveCloudMetadataScope scope, const std::uint64_t bindingRevision)
        : frontend_(&frontend), subject_(subject), prefix_(std::move(prefix)), journalPartition_(journalPartition), scope_(scope),
          bindingRevision_(bindingRevision) {}

    /** @copydoc CloudSaveTransport::Create */
    Result<CloudSaveTransport> CloudSaveTransport::Create(PlatformServicesFrontend &frontend, const Runtime::SaveCloudMetadataScope &scope,
                                                          const PlatformSubjectHandle subject,
                                                          const Runtime::SaveNamespaceAccessRequest &access) {
        const auto *owner = std::get_if<Runtime::UserProfileOwner>(&scope.localNamespace.owner);
        if (!owner || !scope.IsValid() || !subject.IsValid())
            return Result<CloudSaveTransport>::Failure(MakeError(Runtime::SaveErrors::CloudMetadataInvalid));
        if (access.expectedRevision == 0 || access.expected != scope.localNamespace)
            return Result<CloudSaveTransport>::Failure(MakeError(Runtime::SaveErrors::NamespaceStale));
        auto local = Runtime::EncodeSaveNamespaceKey(scope.localNamespace);
        if (local.HasError())
            return Result<CloudSaveTransport>::Failure(local.ErrorValue());
        const auto digest = HashPartition(scope, owner->profile);
        auto prefix = CloudSaveObjectPrefix::Copy(std::as_bytes(std::span{digest.bytes}));
        if (prefix.HasError())
            return Result<CloudSaveTransport>::Failure(prefix.ErrorValue());
        try {
            return Result<CloudSaveTransport>::Success(CloudSaveTransport{frontend, subject, std::move(prefix).Value(),
                                                                          HashJournalPartition(local.Value(), digest), scope,
                                                                          access.expectedRevision});
        } catch (const std::bad_alloc &) {
            return Result<CloudSaveTransport>::Failure(MakeError(Runtime::SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveTransport::CloseSession */
    CloudSaveSessionExit CloudSaveTransport::CloseSession(const Runtime::SaveNamespaceAccessRequest &access,
                                                          const Runtime::SaveCloudRevisionSnapshot *current) noexcept {
        const bool matches = OwnsAccess(access);
        session_.reset();
        subject_ = {};
        if (!matches || !current || current->Metadata().scope != scope_)
            return {};
        const auto &records = current->Metadata().records;
        const auto &entries = current->Index().entries;
        std::size_t conflicts{};
        for (std::size_t i = 0; i < records.size(); ++i)
            if (records[i].state == Runtime::SaveCloudGenerationState::Conflicted ||
                entries[i].publication.cloudState == Runtime::SaveSlotCloudState::Conflict)
                ++conflicts;
        return {conflicts};
    }

    /** @copydoc CloudSaveTransport::ValidateLocalContinuation */
    Result<void> CloudSaveTransport::ValidateLocalContinuation(const Runtime::SaveNamespaceAccessRequest &approved,
                                                               const Runtime::SaveNamespaceBindingSnapshot &binding) const {
        const auto &prior = scope_.localNamespace;
        const auto *local = std::get_if<Runtime::UserProfileOwner>(&approved.expected.owner);
        if (session_ || subject_.IsValid() || !local || approved.expectedRevision <= bindingRevision_ ||
            approved.expected.product != prior.product || approved.expected.environment != prior.environment ||
            local->user == std::get<Runtime::UserProfileOwner>(prior.owner).user)
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::NamespaceStale));
        return Runtime::ValidateSaveNamespaceAccess(approved, binding);
    }

    /** @copydoc CloudSaveTransport::Key */
    Result<CloudSaveObjectKey> CloudSaveTransport::Key(const Runtime::SaveGameSlotId slot) const {
        if (!session_)
            return Result<CloudSaveObjectKey>::Failure(MakeError(RequestErrors::Stale));
        if (!slot.IsValid())
            return Result<CloudSaveObjectKey>::Failure(MakeError(Runtime::SaveErrors::CloudMetadataInvalid));
        const std::array<std::span<const std::byte>, 3> parts{std::as_bytes(std::span{slotDomain}), prefix_.Bytes(),
                                                              std::as_bytes(std::span{slot.Bytes()})};
        const auto suffix = ComputeSha256Fragments(parts);
        constexpr auto digestBytes = Sha256Digest{}.bytes.size();
        std::array<std::byte, 2 * digestBytes> key{};
        const auto end = std::ranges::copy(prefix_.Bytes(), key.begin()).out;
        std::ranges::copy(std::as_bytes(std::span{suffix.bytes}), end);
        return CloudSaveObjectKey::Copy(key);
    }

    /** @copydoc CloudSaveTransport::Admit */
    template <typename T, typename Submit>
    Result<CloudSaveRequest<T>> CloudSaveTransport::Admit(const OperationId operation, Submit submit) const {
        using Response = Result<CloudSaveRequest<T>>;
        if (operation == 0)
            return Response::Failure(MakeError(Runtime::SaveErrors::OperationInvalid));
        if (!session_)
            return Response::Failure(MakeError(RequestErrors::Stale));
        auto request = submit();
        if (request.HasError())
            return Response::Failure(request.ErrorValue());
        return Response::Success({operation, std::move(request).Value(), journalPartition_, bindingRevision_, subject_, session_});
    }

    /** @copydoc CloudSaveTransport::QueryQuota */
    Result<CloudSaveRequest<CloudQuotaObservation>> CloudSaveTransport::QueryQuota(const OperationId operation) const {
        return Admit<CloudQuotaObservation>(operation, [&] {
            const auto allowed = frontend_->CloudWriteByteLimit(subject_);
            if (allowed.HasError())
                return Result<PlatformRequestHandle<CloudQuotaObservation>>::Failure(allowed.ErrorValue());
            return frontend_->QueryCloudQuota(subject_);
        });
    }

    /** @copydoc CloudSaveTransport::PreflightUpload */
    Result<CloudSaveQuotaEstimate> CloudSaveTransport::PreflightUpload(const CloudSaveRequest<CloudQuotaObservation> &request,
                                                                       const PlatformRequestSnapshot<CloudQuotaObservation> &completion,
                                                                       const CloudMutationCapability &capability,
                                                                       const CloudSaveDurableMutation &upload) const {
        using Response = Result<CloudSaveQuotaEstimate>;
        using enum CloudSaveQuotaEstimate;
        const auto &intent = upload.Intent();
        if (!OwnsMutation(upload) || !intent.upload)
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));
        if (const auto *error = RequestBindingError(request))
            return Response::Failure(MakeError(*error));
        if (const auto observed = CheckTerminalObservation(*frontend_, request.Handle(), completion); observed.HasError())
            return Response::Failure(observed.ErrorValue());
        if (const auto *error = completion.terminal->ErrorValue())
            return Response::Failure(*error);
        const auto *usage = completion.terminal->Value();
        if (!usage || completion.state != PlatformRequestState::Succeeded)
            return Response::Failure(MakeError(CloudObjectErrors::InvalidProviderResponse));
        if (auto valid = ValidateCloudQuotaObservation(*usage, capability, subject_); valid.HasError())
            return Response::Failure(valid.ErrorValue());
        if (capability.atomicity != CloudMutationAtomicity::ConditionalAtomicObject)
            return Response::Failure(MakeError(CloudObjectErrors::UnsupportedCapability));
        const auto limit = frontend_->CloudWriteByteLimit(subject_);
        if (limit.HasError())
            return Response::Failure(limit.ErrorValue());
        const auto size = intent.upload->size;
        if (size > limit.Value() || size > capability.maxNamespaceBytes)
            return Response::Failure(MakeError(CloudObjectErrors::PayloadTooLarge));
        if (!intent.revision && usage->objectCount == capability.maxObjectCount)
            return Response::Success(Insufficient);
        if (!usage->usedBytes)
            return Response::Success(Unknown);
        // Replacement does not consume another object. Without the old size its net byte growth is unknown.
        if (size > capability.maxNamespaceBytes - *usage->usedBytes)
            return Response::Success(intent.revision ? Unknown : Insufficient);
        return Response::Success(intent.revision || usage->objectCount ? Fits : Unknown);
    }

    /** @copydoc CloudSaveTransport::CheckDeletion */
    Result<void> CloudSaveTransport::CheckDeletion(const CloudSaveDurableMutation &mutation,
                                                   const CloudSaveRequest<CloudMutationResult> &request,
                                                   const PlatformRequestSnapshot<CloudMutationResult> &completion) const {
        const auto &intent = mutation.Intent();
        if (!OwnsMutation(mutation) || intent.upload || !intent.revision)
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));
        if (const auto *error = RequestBindingError(request))
            return Result<void>::Failure(MakeError(*error));
        if (const auto observed = CheckTerminalObservation(*frontend_, request.Handle(), completion); observed.HasError())
            return observed;
        if (const auto *error = completion.terminal->ErrorValue())
            return Result<void>::Failure(*error);
        const auto *committed = completion.terminal->Value();
        if (!committed || completion.state != PlatformRequestState::Succeeded)
            return Result<void>::Failure(MakeError(CloudObjectErrors::InvalidProviderResponse));
        return ValidateCloudDeleteCompletion(*committed, {subject_, mutation.key_, *intent.revision, MutationId(intent.mutation)},
                                             subject_);
    }

    /** @copydoc CloudSaveTransport::List */
    Result<CloudSaveRequest<CloudObjectPage>> CloudSaveTransport::List(const OperationId operation, const std::uint32_t pageSize,
                                                                       std::optional<CloudListCursor> cursor) const {
        return Admit<CloudObjectPage>(operation, [&] {
            return frontend_->ListCloudObjects({.subject = subject_, .prefix = prefix_, .cursor = std::move(cursor), .pageSize = pageSize});
        });
    }

    /** @copydoc CloudSaveTransport::Read */
    Result<CloudSaveRequest<CloudBlobReadResult>> CloudSaveTransport::Read(const OperationId operation, const Runtime::SaveGameSlotId slot,
                                                                           const std::uint64_t maximumBytes) const {
        return Admit<CloudBlobReadResult>(operation, [&]() -> Result<PlatformRequestHandle<CloudBlobReadResult>> {
            auto key = Key(slot);
            if (key.HasError())
                return Result<PlatformRequestHandle<CloudBlobReadResult>>::Failure(key.ErrorValue());
            return frontend_->ReadCloudObject(
                CloudBlobReadRequest{.subject = subject_, .key = std::move(key).Value(), .maximumBytes = maximumBytes});
        });
    }

    /** @copydoc CloudSaveTransport::DownloadRevision */
    Result<CloudSaveDownload> CloudSaveTransport::DownloadRevision(const OperationId operation, const Runtime::SaveGameSlotId slot,
                                                                   ProviderObjectRevision revision,
                                                                   const std::uint64_t maximumBytes) const {
        if (!revision.IsValid())
            return Result<CloudSaveDownload>::Failure(MakeError(CloudObjectErrors::InvalidRequest));
        return BeginDownload(operation, slot, std::move(revision), maximumBytes);
    }

    /** @copydoc CloudSaveTransport::RefreshForInspection */
    Result<CloudSaveDownload> CloudSaveTransport::RefreshForInspection(const OperationId operation, const Runtime::SaveGameSlotId slot,
                                                                       const std::uint64_t maximumBytes) const {
        return BeginDownload(operation, slot, std::nullopt, maximumBytes);
    }

    /** @copydoc CloudSaveTransport::BeginDownload */
    Result<CloudSaveDownload> CloudSaveTransport::BeginDownload(const OperationId operation, const Runtime::SaveGameSlotId slot,
                                                                std::optional<ProviderObjectRevision> revision,
                                                                const std::uint64_t maximumBytes) const {
        using Response = Result<CloudSaveDownload>;
        auto key = Key(slot);
        if (key.HasError())
            return Response::Failure(key.ErrorValue());
        CloudBlobReadRequest read{subject_, std::move(key).Value(), maximumBytes};
        auto admission = Admit<CloudBlobReadResult>(operation, [&] {
            return frontend_->ReadCloudObject(read);
        });
        if (admission.HasError())
            return Response::Failure(admission.ErrorValue());
        return Response::Success(CloudSaveDownload{slot, std::move(revision), std::move(read), std::move(admission).Value()});
    }

    /** @copydoc CloudSaveTransport::DownloadBindingError */
    const ErrorCodeDescriptor *CloudSaveTransport::DownloadBindingError(const CloudSaveDownload &download) const noexcept {
        if (!session_ || !frontend_->IsOpen())
            return &Runtime::SaveErrors::CloudMetadataStale;
        const auto *error = RequestBindingError(download.Request());
        return error == &Runtime::SaveErrors::NamespaceStale ? &Runtime::SaveErrors::CloudMetadataStale : error;
    }

    /** @copydoc CloudSaveTransport::DownloadTargetError */
    const ErrorCodeDescriptor *CloudSaveTransport::DownloadTargetError(const CloudSaveDownload &download,
                                                                       const Runtime::SaveSlotLifecycleTarget &target,
                                                                       const Runtime::SaveCloudRevisionSnapshot &expected) const noexcept {
        if (!OwnsAccess(target.address.namespaceAccess) || expected.Metadata().scope != scope_ || target.address.slot != download.slot_)
            return &Runtime::SaveErrors::CloudMetadataStale;
        return DownloadBindingError(download);
    }

    /** @copydoc CloudSaveTransport::OwnsAccess */
    bool CloudSaveTransport::OwnsAccess(const Runtime::SaveNamespaceAccessRequest &access) const noexcept {
        return session_ && access.expected == scope_.localNamespace && access.expectedRevision == bindingRevision_;
    }

    /** @copydoc CloudSaveTransport::OwnsMutation */
    bool CloudSaveTransport::OwnsMutation(const CloudSaveDurableMutation &mutation) const noexcept {
        return session_ && mutation.partition_ == journalPartition_ && mutation.bindingRevision_ == bindingRevision_ &&
               mutation.subject_ == subject_;
    }

    /** @copydoc CloudSaveTransport::ImportDownload */
    Result<Runtime::SaveSlotLifecycleResult> CloudSaveTransport::ImportDownload(
        Runtime::SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download,
        const PlatformRequestSnapshot<CloudBlobReadResult> &completion, const CloudSaveImportTarget &target,
        const CancellationToken &cancellation, const CloudSaveQuarantinePolicy *quarantine) const {
        using Response = Result<Runtime::SaveSlotLifecycleResult>;
        const auto &destination = target.destination;
        const auto &access = destination.address.namespaceAccess;
        if (!OwnsAccess(access))
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));
        if (const auto *error = DownloadBindingError(download))
            return Response::Failure(MakeError(*error));
        if (!download.revision_ || destination.generation || destination.address.slot == download.slot_)
            return Response::Failure(MakeError(Runtime::SaveErrors::StoragePermissionDenied));
        if (cancellation.IsCancellationRequested())
            return Response::Failure(MakeError(Runtime::SaveErrors::OperationCancelled));
        const auto read = CheckDownloadRead(*frontend_, download.Request(), completion, download.read_, download.revision_);
        if (read.HasError())
            return Response::Failure(read.ErrorValue());
        const auto current = lifecycle.ReadCloudRevision(access, scope_);
        if (current.HasError())
            return Response::Failure(current.ErrorValue());
        if (current.Value().Index().revision != destination.catalogRevision)
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));

        try {
            auto imported = lifecycle.ImportVerified({.kind = Runtime::SaveSlotLifecycleKind::Import,
                                                      .source = destination,
                                                      .imported = StageDownload(*read.Value()),
                                                      .importSource = target.sourceScope,
                                                      .display = target.display},
                                                     download.slot_, cancellation);
            return FinishDownload(std::move(imported), *read.Value(), journalPartition_, quarantine, cancellation);
        } catch (const std::bad_alloc &) {
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveTransport::ApplyDownload */
    Result<Runtime::SaveSlotLifecycleResult> CloudSaveTransport::ApplyDownload(
        Runtime::SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download,
        const PlatformRequestSnapshot<CloudBlobReadResult> &completion, const Runtime::SaveSlotLifecycleTarget &target,
        const Runtime::SaveCloudRevisionSnapshot &expected, const CancellationToken &cancellation,
        const CloudSaveQuarantinePolicy *quarantine, const std::span<const Runtime::ImmutableSaveArchive> ancestors) const {
        using Response = Result<Runtime::SaveSlotLifecycleResult>;
        if (const auto *error = DownloadTargetError(download, target, expected))
            return Response::Failure(MakeError(*error));
        if (!download.revision_)
            return Response::Failure(MakeError(Runtime::SaveErrors::StoragePermissionDenied));
        if (cancellation.IsCancellationRequested())
            return Response::Failure(MakeError(Runtime::SaveErrors::OperationCancelled));
        const auto read = CheckDownloadRead(*frontend_, download.Request(), completion, download.read_, download.revision_);
        if (read.HasError())
            return Response::Failure(read.ErrorValue());
        try {
            const auto key = download.read_.key.Bytes();
            const auto revision = download.revision_->Bytes();
            Runtime::SaveCloudObjectRef object{.key = {key.begin(), key.end()},
                                               .revision = std::vector<std::byte>{revision.begin(), revision.end()}};
            auto applied =
                lifecycle.ApplyCloudDescendant(target, expected, std::move(object), StageDownload(*read.Value()), cancellation, ancestors);
            const auto &rejection = Runtime::SaveErrors::CloudArchiveRejected;
            if (applied.HasError() && applied.ErrorValue().code.Value() == rejection.code.Value() &&
                applied.ErrorValue().domain.Value() == rejection.domain.Value())
                return FinishDownload(std::move(applied), *read.Value(), journalPartition_, quarantine, cancellation);
            return applied;
        } catch (const std::bad_alloc &) {
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveTransport::InspectDownload */
    Result<Runtime::SaveCloudConflictSnapshot> CloudSaveTransport::InspectDownload(
        Runtime::SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download,
        const PlatformRequestSnapshot<CloudBlobReadResult> &completion, const Runtime::SaveSlotLifecycleTarget &target,
        const Runtime::SaveCloudRevisionSnapshot &expected, const CancellationToken &cancellation,
        const std::span<const Runtime::ImmutableSaveArchive> ancestors) const {
        using Response = Result<Runtime::SaveCloudConflictSnapshot>;
        if (const auto *error = DownloadTargetError(download, target, expected))
            return Response::Failure(MakeError(*error));
        if (cancellation.IsCancellationRequested())
            return Response::Failure(MakeError(Runtime::SaveErrors::OperationCancelled));
        const auto read = CheckDownloadRead(*frontend_, download.Request(), completion, download.read_, download.revision_);
        if (read.HasError())
            return Response::Failure(read.ErrorValue());
        try {
            return lifecycle.InspectCloudDownload(target, expected, StageDownload(*read.Value()), cancellation, ancestors);
        } catch (const std::bad_alloc &) {
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveTransport::DispatchMutation */
    Result<CloudSaveRequest<CloudMutationResult>> CloudSaveTransport::DispatchMutation(const OperationId operation,
                                                                                       const CloudSaveDurableMutation &mutation,
                                                                                       std::optional<CloudBlobOwnedBytes> bytes) const {
        return Admit<CloudMutationResult>(operation, [&]() -> Result<PlatformRequestHandle<CloudMutationResult>> {
            using Response = Result<PlatformRequestHandle<CloudMutationResult>>;
            if (!OwnsMutation(mutation))
                return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));
            const auto &intent = mutation.intent_;
            if (intent.upload.has_value() != bytes.has_value())
                return Response::Failure(MakeError(CloudObjectErrors::InvalidRequest));
            if (!intent.upload)
                return frontend_->DeleteCloudObject({.subject = subject_,
                                                     .key = mutation.key_,
                                                     .expectedRevision = *intent.revision,
                                                     .mutation = MutationId(intent.mutation)});
            if (bytes->Bytes().size() != intent.upload->size)
                return Response::Failure(MakeError(CloudObjectErrors::IntegrityMismatch));

            CloudWritePrecondition condition = CloudCreateIfAbsent{};
            if (intent.revision)
                condition = CloudMatchProviderRevision{*intent.revision};
            return frontend_->WriteCloudObject({.subject = subject_,
                                                .key = mutation.key_,
                                                .bytes = std::move(*bytes),
                                                .expectedDigest = intent.upload->digest,
                                                .precondition = std::move(condition),
                                                .mutation = MutationId(intent.mutation)});
        });
    }

    /** @copydoc CloudSaveTransport::ConfirmUpload */
    Result<Runtime::SaveCloudRevisionSnapshot> CloudSaveTransport::ConfirmUpload(const CloudSaveDurableMutation &mutation,
                                                                                 const CloudMutationResult &completion,
                                                                                 const Runtime::SaveCloudRevisionSnapshot &current) const {
        using Response = Result<Runtime::SaveCloudRevisionSnapshot>;
        const auto *selected = FindUploadSelection(mutation, current);
        if (!selected)
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));
        const auto &intent = mutation.intent_;
        if (auto checked = CheckUploadCompletion(completion, intent, subject_, mutation.key_); checked.HasError())
            return Response::Failure(checked.ErrorValue());

        const auto &currentMetadata = current.Metadata();
        const auto &head = *completion.committedObject;
        if (selected->lastConfirmed == intent.mutation && selected->state == Runtime::SaveCloudGenerationState::Clean &&
            MatchesPrecondition(selected->object, mutation.key_, head.revision))
            return Response::Success(current);
        if (!CanApplyUpload(*selected, mutation.key_, intent.revision) ||
            currentMetadata.revision == std::numeric_limits<std::uint64_t>::max())
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));

        try {
            auto candidate = currentMetadata;
            ++candidate.revision;
            auto &record = candidate.records[static_cast<std::size_t>(selected - currentMetadata.records.data())];
            const auto key = mutation.key_.Bytes();
            const auto revision = head.revision.Bytes();
            record.object = {.key = {key.begin(), key.end()}, .revision = std::vector<std::byte>{revision.begin(), revision.end()}};
            record.state = Runtime::SaveCloudGenerationState::Clean;
            record.lastConfirmed = intent.mutation;
            return Runtime::SaveCloudRevisionSnapshot::Create(current.Index(), scope_, std::move(candidate));
        } catch (const std::bad_alloc &) {
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveTransport::FindUploadSelection */
    const Runtime::SaveCloudGenerationRecord *CloudSaveTransport::FindUploadSelection(
        const CloudSaveDurableMutation &mutation, const Runtime::SaveCloudRevisionSnapshot &current) const {
        const auto &metadata = current.Metadata();
        const auto &intent = mutation.intent_;
        if (!OwnsMutation(mutation) || !frontend_->IsOpen() || metadata.scope != scope_ || !intent.upload)
            return nullptr;
        const auto selected = std::ranges::lower_bound(metadata.records, intent.slot, {}, &Runtime::SaveCloudGenerationRecord::slot);
        if (selected == metadata.records.end() || selected->slot != intent.slot || selected->generation != intent.generation ||
            selected->archive != intent.archive)
            return nullptr;
        return &*selected;
    }

    /** @copydoc CloudSaveTransport::PublishUploadConfirmation */
    Result<void> CloudSaveTransport::PublishUploadConfirmation(Runtime::SaveSlotLifecycle &lifecycle,
                                                               const Runtime::SaveNamespaceAccessRequest &access,
                                                               const CloudSaveDurableMutation &mutation,
                                                               const CloudSaveRequest<CloudMutationResult> &request,
                                                               const PlatformRequestSnapshot<CloudMutationResult> &completion) const {
        if (const auto *error = RequestBindingError(request))
            return Result<void>::Failure(MakeError(*error));
        if (const auto observed = CheckTerminalObservation(*frontend_, request.Handle(), completion); observed.HasError())
            return observed;
        if (const auto *error = completion.terminal->ErrorValue())
            return Result<void>::Failure(*error);
        const auto *committed = completion.terminal->Value();
        if (!committed || completion.state != PlatformRequestState::Succeeded)
            return Result<void>::Failure(MakeError(CloudObjectErrors::InvalidProviderResponse));
        return PublishUploadEvidence(lifecycle, access, mutation, *committed);
    }

    /** @copydoc CloudSaveTransport::ProbeUpload */
    Result<CloudSaveUploadProbe> CloudSaveTransport::ProbeUpload(const OperationId operation,
                                                                 const CloudSaveDurableMutation &mutation) const {
        using Response = Result<CloudSaveUploadProbe>;
        if (!OwnsMutation(mutation) || !mutation.intent_.upload)
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));
        const auto limits = frontend_->ServiceLimits(PlatformServiceKind::Cloud);
        if (limits.HasError())
            return Response::Failure(limits.ErrorValue());
        const auto maximumBytes = limits.Value().maxPayloadBytes;
        auto request = Read(operation, mutation.intent_.slot, maximumBytes);
        if (request.HasError())
            return Response::Failure(request.ErrorValue());
        return Response::Success(CloudSaveUploadProbe{mutation, maximumBytes, std::move(request).Value()});
    }

    /** @copydoc CloudSaveTransport::ObserveUpload */
    Result<std::optional<CloudMutationResult>> CloudSaveTransport::ObserveUpload(
        const CloudSaveUploadProbe &probe, const PlatformRequestSnapshot<CloudBlobReadResult> &completion) const {
        using Response = Result<std::optional<CloudMutationResult>>;
        if (const auto *error = RequestBindingError(probe.Request()))
            return Response::Failure(MakeError(*error));
        if (const auto observed = CheckTerminalObservation(*frontend_, probe.Request().Handle(), completion); observed.HasError())
            return Response::Failure(observed.ErrorValue());

        const auto &mutation = probe.mutation_;
        const auto &intent = mutation.intent_;
        if (const auto *error = completion.terminal->ErrorValue()) {
            const auto &missing = CloudObjectErrors::NotFound;
            if (completion.state != PlatformRequestState::Failed || error->code.Value() != missing.code.Value() ||
                error->domain.Value() != missing.domain.Value())
                return Response::Failure(*error);
            if (intent.revision)
                return Response::Failure(MakeError(CloudObjectErrors::PreconditionFailed));
            return Response::Success(std::nullopt);
        }

        const auto *read = completion.terminal->Value();
        if (!read || completion.state != PlatformRequestState::Succeeded)
            return Response::Failure(MakeError(CloudObjectErrors::InvalidProviderResponse));
        const CloudBlobReadRequest request{subject_, mutation.key_, probe.maximumBytes_};
        if (const auto valid = ValidateCloudBlobReadCompletion(*read, request, subject_); valid.HasError())
            return Response::Failure(valid.ErrorValue());
        auto head = read->head;
        if (head.revision == intent.revision)
            return Response::Success(std::nullopt);
        if (head.sizeBytes != intent.upload->size)
            return Response::Failure(MakeError(CloudObjectErrors::PreconditionFailed));
        if (!head.transportDigest)
            head.transportDigest = ComputeSha256(read->bytes.Bytes());
        if (head.transportDigest != intent.upload->digest)
            return Response::Failure(MakeError(CloudObjectErrors::PreconditionFailed));
        return Response::Success(CloudMutationResult{.subject = read->subject,
                                                     .sessionGeneration = read->sessionGeneration,
                                                     .key = mutation.key_,
                                                     .mutation = MutationId(intent.mutation),
                                                     .committedObject = std::move(head)});
    }

    /** @copydoc CloudSaveTransport::ReconcileUpload */
    Result<CloudSaveUploadRecovery> CloudSaveTransport::ReconcileUpload(Runtime::SaveSlotLifecycle &lifecycle,
                                                                        const Runtime::SaveNamespaceAccessRequest &access,
                                                                        const CloudSaveUploadProbe &probe,
                                                                        const PlatformRequestSnapshot<CloudBlobReadResult> &completion,
                                                                        const CancellationToken &cancellation) const {
        using Response = Result<CloudSaveUploadRecovery>;
        const auto &mutation = probe.mutation_;
        if (!OwnsAccess(access) || !OwnsMutation(mutation) || !frontend_->IsOpen())
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));
        const auto observed = ObserveUpload(probe, completion);
        if (observed.HasError())
            return Response::Failure(observed.ErrorValue());
        if (observed.Value()) {
            const auto published = PublishUploadEvidence(lifecycle, access, mutation, *observed.Value());
            if (published.HasError())
                return Response::Failure(published.ErrorValue());
            return Response::Success({});
        }

        // A read may confirm an earlier commit after reconnect even if the new binding no longer allows conditional writes.
        const auto writeLimit = frontend_->CloudWriteByteLimit(subject_);
        if (writeLimit.HasError())
            return Response::Failure(writeLimit.ErrorValue());
        const auto &upload = *mutation.intent_.upload;
        if (upload.size > writeLimit.Value())
            return Response::Failure(MakeError(CloudObjectErrors::PayloadTooLarge));
        const auto current = lifecycle.ReadCloudRevision(access, scope_);
        if (current.HasError())
            return Response::Failure(current.ErrorValue());
        const auto *selected = FindUploadSelection(mutation, current.Value());
        if (!selected || !CanApplyUpload(*selected, mutation.key_, mutation.intent_.revision))
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));
        // Clean binds this exact immutable generation to the old revision. A reused token cannot prove an unchanged head.
        if (selected->state == Runtime::SaveCloudGenerationState::Clean) {
            const auto *read = completion.terminal->Value();
            if (!read || read->head.sizeBytes != upload.size)
                return Response::Failure(MakeError(CloudObjectErrors::IntegrityMismatch));
            const auto &digest = read->head.transportDigest;
            if ((digest ? *digest : ComputeSha256(read->bytes.Bytes())) != upload.digest)
                return Response::Failure(MakeError(CloudObjectErrors::IntegrityMismatch));
        }
        const Runtime::SaveSlotLifecycleTarget target{.address = {.namespaceAccess = access, .slot = selected->slot},
                                                      .catalogRevision = current.Value().Index().revision,
                                                      .generation = selected->generation};
        auto retry = RestageUpload(lifecycle, target, mutation, writeLimit.Value(), cancellation);
        if (retry.HasError())
            return Response::Failure(retry.ErrorValue());
        return Response::Success({.retry = std::move(retry).Value()});
    }
}  // namespace Horo::Application
