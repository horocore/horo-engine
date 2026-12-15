#include "Horo/Application/CloudSaveReplayQueue.h"

#include "Horo/Application/CloudSaveTransport.h"

#include <algorithm>
#include <cstdint>
#include <new>
#include <string_view>

namespace Horo::Application {
    namespace {
        using namespace Runtime;
        using State = CloudSaveReplayState;
        using Record = CloudSaveReplayRecord;
        using Schedule = std::vector<Record>;
        using Bytes = std::vector<std::uint8_t>;

        constexpr std::string_view domain = "horo.cloud-save.replay.v1";
        constexpr auto identityBytes = SaveIdentityDetail::Bytes{}.size();
        constexpr auto digestBytes = Sha256Digest{}.bytes.size();
        constexpr auto envelopeBytes = domain.size() + 2 * digestBytes;
        constexpr auto recordBytes = 2 * identityBytes + 2 * sizeof(std::uint64_t) + 3;
        constexpr std::size_t maximumRecords = 1024;
        constexpr std::uint8_t attemptLimit = 16;

        /** @brief Uncertain work is neither replaceable nor eligible for expiry. */
        bool Active(const Record &record) noexcept {
            return record.state == State::Pending || record.state == State::Reconciling;
        }

        /** @brief Rejects invalid schedules before using persisted values for retry calculations. */
        bool Valid(const Record &record) noexcept {
            return record.mutation.IsValid() && record.slot.IsValid() && record.due <= record.expires && record.expires != 0 &&
                   record.maximumAttempts != 0 && record.maximumAttempts <= attemptLimit && record.attempts <= record.maximumAttempts &&
                   record.state <= State::Superseded && (record.state != State::Pending || record.attempts < record.maximumAttempts) &&
                   (record.attempts != 0 || record.state == State::Pending || record.state == State::Expired ||
                    record.state == State::Superseded);
        }

        /** @brief Encodes the fixed-width index without a second copy of mutation evidence. */
        Bytes Encode(const Schedule &records, const Sha256Digest &partition) {
            Bytes bytes;
            bytes.reserve(envelopeBytes + recordBytes * records.size());
            const auto append = [&bytes](const auto &range) {
                bytes.insert(bytes.end(), range.begin(), range.end());
            };
            append(domain);
            append(partition.bytes);
            for (const auto &record : records) {
                append(record.mutation.Bytes());
                append(record.slot.Bytes());
                for (const auto time : {record.due, record.expires})
                    for (int shift = 56; shift >= 0; shift -= 8)
                        bytes.push_back(static_cast<std::uint8_t>(time >> shift));
                bytes.push_back(record.attempts);
                bytes.push_back(record.maximumAttempts);
                bytes.push_back(static_cast<std::uint8_t>(record.state));
            }
            append(ComputeSha256(std::as_bytes(std::span{bytes})).bytes);
            return bytes;
        }

        /** @brief Decodes exactly one length-checked fixed record, with big-endian durable times. */
        std::optional<Record> DecodeRecord(std::span<const std::uint8_t> bytes) {
            const auto identity = [&bytes] {
                SaveIdentityDetail::Bytes id{};
                std::ranges::copy(bytes.first(identityBytes), id.begin());
                bytes = bytes.subspan(identityBytes);
                return id;
            };
            const auto time = [&bytes] {
                std::uint64_t value{};
                for (const auto byte : bytes.first(sizeof(value)))
                    value = (value << 8U) | byte;
                bytes = bytes.subspan(sizeof(value));
                return value;
            };
            const auto mutation = SaveCloudMutationId::FromBytes(identity());
            const auto slot = SaveGameSlotId::FromBytes(identity());
            if (mutation.HasError() || slot.HasError())
                return std::nullopt;
            Record record{mutation.Value(), slot.Value(), time(), time(), bytes[0], bytes[1], static_cast<State>(bytes[2])};
            return Valid(record) ? std::optional{record} : std::nullopt;
        }

        /** @brief Rejects partial, foreign, ambiguous or non-canonical schedules as a whole. */
        Result<Schedule> Decode(std::span<const std::uint8_t> bytes, const Sha256Digest &partition) {
            using Response = Result<Schedule>;
            if (bytes.size() < envelopeBytes || (bytes.size() - envelopeBytes) % recordBytes != 0)
                return Response::Failure(MakeError(SaveErrors::CloudMetadataInvalid));
            const auto body = bytes.first(bytes.size() - digestBytes);
            if (!std::ranges::equal(body.first(domain.size()), domain) ||
                !std::ranges::equal(body.subspan(domain.size(), digestBytes), partition.bytes) ||
                !std::ranges::equal(ComputeSha256(std::as_bytes(body)).bytes, bytes.last(digestBytes)))
                return Response::Failure(MakeError(SaveErrors::CloudMetadataInvalid));
            bytes = body.subspan(domain.size() + digestBytes);
            Schedule records;
            records.reserve(bytes.size() / recordBytes);
            while (!bytes.empty()) {
                const auto row = DecodeRecord(bytes.first(recordBytes));
                if (!row || std::ranges::any_of(records, [&row](const Record &old) {
                    return old.mutation == row->mutation || (old.slot == row->slot && Active(old) && Active(*row));
                }))
                    return Response::Failure(MakeError(SaveErrors::CloudMetadataInvalid));
                records.push_back(*row);
                bytes = bytes.subspan(recordBytes);
            }
            return Response::Success(std::move(records));
        }

        /** @brief Allows only a proven direct successor or the explicit deletion of the exact pending generation. */
        bool CanSupersede(const CloudSaveMutationIntent &prior, const CloudSaveMutationIntent &next) noexcept {
            if (!prior.upload || prior.revision != next.revision)
                return false;
            if (next.upload)
                return next.parent == prior.generation;
            return next.generation == prior.generation && next.archive == prior.archive;
        }

        /** @brief Spreads retries deterministically across mutations without allowing time overflow or expiry extension. */
        std::uint64_t RetryAt(const Record &record, const std::uint64_t now) noexcept {
            const std::uint64_t base = 250ULL << std::min<unsigned>(record.attempts - 1U, 7U);
            const auto jitter = record.mutation.Bytes().back() * base / 512U;
            return now + std::min(record.expires - now, base + jitter);
        }

        /** @brief Suppresses private storage paths while retaining a distinct unknown publication status. */
        Error StorageFailure(const bool uncertain = false) {
            return MakeError(uncertain ? SaveErrors::SlotCommitOutcomeUnknown : FileStorageErrors::IoFailed);
        }
    }  // namespace

    CloudSaveReplayQueue::CloudSaveReplayQueue(DurableFileSystem &files, std::filesystem::path path,
                                               const CloudSaveMutationJournal &journal, std::size_t capacity, ExclusiveFileLock lease)
        : files_(&files), path_(std::move(path)), journal_(&journal), capacity_(capacity), lease_(std::move(lease)) {}

    /** @copydoc CloudSaveReplayQueue::Open */
    Result<CloudSaveReplayQueue> CloudSaveReplayQueue::Open(DurableFileSystem &files, const std::filesystem::path &root,
                                                            const CloudSaveMutationJournal &journal, const std::size_t capacity) {
        try {
            using Response = Result<CloudSaveReplayQueue>;
            if (!root.is_absolute() || root != root.lexically_normal() || capacity == 0 || capacity > maximumRecords)
                return Response::Failure(MakeError(SaveErrors::StoragePolicyInvalid));
            const auto &partition = journal.transport_->journalPartition_;
            const auto name = FormatSha256(partition).substr(std::string_view{"sha256:"}.size());
            auto lock = files.TryAcquireExclusive(root / (name + ".lock"), "horo.cloud-save.replay");
            if (lock.HasError() || !lock.Value())
                return Response::Failure(StorageFailure());
            CloudSaveReplayQueue queue{files, root / (name + ".queue"), journal, capacity, std::move(lock).Value()};
            const auto entry = files.InspectEntry(queue.path_);
            if (entry.HasError())
                return Response::Failure(StorageFailure());
            if (entry.Value()) {
                if (entry.Value()->kind != FileEntryKind::RegularFile || entry.Value()->hardLinks != 1)
                    return Response::Failure(MakeError(FileStorageErrors::UnsafeObject));
                const auto bytes = files.ReadFileBounded(queue.path_, envelopeBytes + capacity * recordBytes);
                if (bytes.HasError())
                    return Response::Failure(StorageFailure());
                auto records = Decode(bytes.Value(), partition);
                if (records.HasError())
                    return Response::Failure(records.ErrorValue());
                queue.records_ = std::move(records).Value();
                if (files.SyncDirectory(root).HasError())
                    return Response::Failure(StorageFailure(true));
            }
            return Response::Success(std::move(queue));
        } catch (const std::bad_alloc &) {
            return Result<CloudSaveReplayQueue>::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveReplayQueue::Publish */
    Result<void> CloudSaveReplayQueue::Publish(Schedule next, const CancellationToken &cancellation) {
        if (!lease_ || uncertain_)
            return Result<void>::Failure(StorageFailure(uncertain_));
        if (cancellation.IsCancellationRequested())
            return Result<void>::Failure(MakeError(SaveErrors::OperationCancelled));
        const auto bytes = Encode(next, journal_->transport_->journalPartition_);
        auto staged = path_;
        staged.replace_extension(".pending");
        const auto previous = files_->InspectEntry(staged);
        if (previous.HasError())
            return Result<void>::Failure(StorageFailure());
        if (previous.Value() && (previous.Value()->kind != FileEntryKind::RegularFile || previous.Value()->hardLinks != 1 ||
                                 files_->RemoveDurable(staged).HasError()))
            return Result<void>::Failure(StorageFailure());
        bool created{};
        AtomicFileReplacementReceipt receipt;
        const auto fail = [&](const ErrorCodeDescriptor &reason) {
            if (receipt.WasCommitted()) {
                uncertain_ = true;
                return Result<void>::Failure(StorageFailure(true));
            }
            if (created && files_->RemoveDurable(staged).HasError())
                return Result<void>::Failure(WithCause(StorageFailure(), MakeError(reason)));
            return Result<void>::Failure(MakeError(reason));
        };
        try {
            if (files_->WritePrivateDurable(staged, std::as_bytes(std::span{bytes}), created).HasError() || !created)
                return fail(FileStorageErrors::IoFailed);
            if (cancellation.IsCancellationRequested())
                return fail(SaveErrors::OperationCancelled);
            if (files_->AtomicReplaceTracked(staged, path_, receipt).HasError() || !receipt.WasCommitted())
                return fail(FileStorageErrors::IoFailed);
        } catch (const std::bad_alloc &) {
            return fail(SaveErrors::CloudMetadataAllocationFailed);
        }
        records_ = std::move(next);
        return Result<void>::Success();
    }

    /** @copydoc CloudSaveReplayQueue::CheckSelection */
    Result<void> CloudSaveReplayQueue::CheckSelection(SaveSlotLifecycle &lifecycle, const SaveNamespaceAccessRequest &access,
                                                      const CloudSaveMutationIntent &intent, const CancellationToken &cancellation) const {
        if (!journal_->MatchesAccess(access))
            return Result<void>::Failure(MakeError(SaveErrors::NamespaceStale));
        const auto pair = lifecycle.ReadCloudRevision(access, journal_->transport_->scope_);
        if (pair.HasError())
            return Result<void>::Failure(pair.ErrorValue());
        if (!intent.upload) {
            const auto deleted = lifecycle.ListDeleted(access);
            if (deleted.HasError())
                return Result<void>::Failure(deleted.ErrorValue());
            const auto exact = [&intent](const SaveSlotCatalogEntry &entry) {
                return entry.publication.slot == intent.slot && entry.publication.generation == intent.generation &&
                       entry.publication.archiveContent == intent.archive;
            };
            if (deleted.Value().revision != pair.Value().Index().revision || !std::ranges::any_of(deleted.Value().entries, exact))
                return Result<void>::Failure(MakeError(SaveErrors::SlotCommitGenerationStale));
            return Result<void>::Success();
        }
        const auto &records = pair.Value().Metadata().records;
        const auto row = std::ranges::find(records, intent.slot, &SaveCloudGenerationRecord::slot);
        if (row == records.end() || row->generation != intent.generation || row->archive != intent.archive ||
            row->state == SaveCloudGenerationState::Deleted || row->state == SaveCloudGenerationState::Conflicted ||
            row->state == SaveCloudGenerationState::Downloading)
            return Result<void>::Failure(MakeError(SaveErrors::SlotCommitGenerationStale));
        if (!row->object && intent.revision)
            return Result<void>::Failure(MakeError(SaveErrors::CloudMetadataStale));
        if (row->object) {
            const auto key = journal_->transport_->Key(intent.slot);
            const auto &expected = row->object->revision;
            if (key.HasError() || !std::ranges::equal(key.Value().Bytes(), row->object->key) ||
                expected.has_value() != intent.revision.has_value() ||
                (expected && !std::ranges::equal(*expected, intent.revision->Bytes())))
                return Result<void>::Failure(MakeError(SaveErrors::CloudMetadataStale));
        }
        const SaveSlotLifecycleTarget target{{access, intent.slot}, pair.Value().Index().revision, intent.generation};
        const auto exported = lifecycle.ExportVerified(target, PlatformServices::MaximumCloudObjectPayloadBytes, cancellation);
        if (exported.HasError())
            return Result<void>::Failure(exported.ErrorValue());
        const auto &bytes = *exported.Value().archive.bytes;
        if (exported.Value().parent != intent.parent || bytes.size() != intent.upload->size ||
            ComputeSha256(bytes) != intent.upload->digest)
            return Result<void>::Failure(MakeError(PlatformServices::CloudObjectErrors::IntegrityMismatch));
        return Result<void>::Success();
    }

    /** @copydoc CloudSaveReplayQueue::Enqueue */
    Result<CloudSaveReplayRecord> CloudSaveReplayQueue::Enqueue(SaveSlotLifecycle &lifecycle, const SaveNamespaceAccessRequest &access,
                                                                CloudSaveMutationIntent intent, const std::uint64_t now,
                                                                const std::uint64_t expires, const std::uint8_t maximumAttempts,
                                                                const CancellationToken &cancellation) {
        try {
            using Response = Result<Record>;
            if (!lease_ || uncertain_)
                return Response::Failure(StorageFailure(uncertain_));
            if (!journal_->MatchesAccess(access))
                return Response::Failure(MakeError(SaveErrors::NamespaceStale));
            const auto prior = std::ranges::find(records_, intent.mutation, &Record::mutation);
            if (prior != records_.end()) {
                const auto proof = journal_->Load(intent.mutation, cancellation);
                if (proof.HasError())
                    return Response::Failure(proof.ErrorValue());
                if (!proof.Value() || proof.Value()->Intent() != intent)
                    return Response::Failure(MakeError(FileStorageErrors::Conflict));
                return Response::Success(*prior);
            }
            const Record pending{intent.mutation, intent.slot, now, expires, 0, maximumAttempts};
            if (!Valid(pending) || now >= expires)
                return Response::Failure(MakeError(SaveErrors::CloudMetadataInvalid));
            if (records_.size() == capacity_)
                return Response::Failure(MakeError(SaveErrors::CloudMetadataLimitExceeded));
            if (auto selected = CheckSelection(lifecycle, access, intent, cancellation); selected.HasError())
                return Response::Failure(selected.ErrorValue());
            auto next = records_;
            for (auto &row : next) {
                if (row.slot != intent.slot || !Active(row))
                    continue;
                if (row.state == State::Reconciling)
                    return Response::Failure(MakeError(SaveErrors::OperationInProgress));
                const auto previous = journal_->Load(row.mutation, cancellation);
                if (previous.HasError())
                    return Response::Failure(previous.ErrorValue());
                if (!previous.Value() || !CanSupersede(previous.Value()->Intent(), intent))
                    return Response::Failure(MakeError(SaveErrors::SlotGenerationConflict));
                row.state = State::Superseded;
            }
            next.push_back(pending);
            const auto proof = journal_->Persist(std::move(intent), cancellation);
            if (proof.HasError())
                return Response::Failure(proof.ErrorValue());
            if (auto stored = Publish(std::move(next), cancellation); stored.HasError())
                return Response::Failure(stored.ErrorValue());
            return Response::Success(pending);
        } catch (const std::bad_alloc &) {
            return Result<CloudSaveReplayRecord>::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveReplayQueue::Begin */
    Result<CloudSaveReplayAttempt> CloudSaveReplayQueue::Begin(SaveSlotLifecycle &lifecycle, const SaveNamespaceAccessRequest &access,
                                                               const SaveCloudMutationId mutation, const std::uint64_t now,
                                                               const CancellationToken &cancellation) {
        try {
            using Response = Result<CloudSaveReplayAttempt>;
            if (!journal_->MatchesAccess(access))
                return Response::Failure(MakeError(SaveErrors::NamespaceStale));
            auto next = records_;
            const auto row = std::ranges::find(next, mutation, &Record::mutation);
            if (row == next.end() || row->state != State::Pending)
                return Response::Failure(MakeError(SaveErrors::OperationTransitionInvalid));
            if (now >= row->expires) {
                row->state = State::Expired;
                if (auto stored = Publish(std::move(next), cancellation); stored.HasError())
                    return Response::Failure(stored.ErrorValue());
                return Response::Failure(MakeError(SaveErrors::OperationDeadlineExceeded));
            }
            if (now < row->due)
                return Response::Failure(MakeError(SaveErrors::OperationInProgress));
            auto proof = journal_->Load(mutation, cancellation);
            if (proof.HasError())
                return Response::Failure(proof.ErrorValue());
            if (!proof.Value() || proof.Value()->Intent().slot != row->slot)
                return Response::Failure(MakeError(SaveErrors::CloudMetadataInvalid));
            const auto limit = journal_->UploadByteLimit();
            if (limit.HasError())
                return Response::Failure(limit.ErrorValue());
            const auto &intent = proof.Value()->Intent();
            if (intent.upload && intent.upload->size > limit.Value())
                return Response::Failure(MakeError(PlatformServices::CloudObjectErrors::PayloadTooLarge));
            if (auto selected = CheckSelection(lifecycle, access, intent, cancellation); selected.HasError())
                return Response::Failure(selected.ErrorValue());
            row->state = State::Reconciling;
            row->due = now;
            const auto number = ++row->attempts;
            if (auto stored = Publish(std::move(next), cancellation); stored.HasError())
                return Response::Failure(stored.ErrorValue());
            return Response::Success({std::move(proof).Value().value(), number});
        } catch (const std::bad_alloc &) {
            return Result<CloudSaveReplayAttempt>::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveReplayQueue::CheckAttempt */
    Result<std::size_t> CloudSaveReplayQueue::CheckAttempt(const SaveNamespaceAccessRequest &access, const CloudSaveReplayAttempt &attempt,
                                                           const std::uint64_t now, const bool allowConfirmed) const {
        using Response = Result<std::size_t>;
        if (!lease_ || uncertain_)
            return Response::Failure(StorageFailure(uncertain_));
        if (!journal_->MatchesAccess(access) || !journal_->transport_->OwnsMutation(attempt.mutation))
            return Response::Failure(MakeError(SaveErrors::NamespaceStale));
        const auto &intent = attempt.mutation.Intent();
        const auto row = std::ranges::find(records_, intent.mutation, &Record::mutation);
        if (row == records_.end() || row->slot != intent.slot || row->attempts != attempt.number || now < row->due ||
            (row->state != State::Reconciling && !(allowConfirmed && row->state == State::Confirmed)))
            return Response::Failure(MakeError(SaveErrors::OperationTransitionInvalid));
        const auto proof = journal_->Load(row->mutation);
        if (proof.HasError())
            return Response::Failure(proof.ErrorValue());
        if (!proof.Value() || proof.Value()->Intent() != intent)
            return Response::Failure(MakeError(SaveErrors::CloudMetadataStale));
        return Response::Success(static_cast<std::size_t>(row - records_.begin()));
    }

    /** @copydoc CloudSaveReplayQueue::DispatchDeletion */
    Result<CloudSaveDeletionDispatch> CloudSaveReplayQueue::DispatchDeletion(SaveSlotLifecycle &lifecycle,
                                                                             const SaveNamespaceAccessRequest &access,
                                                                             const CloudSaveReplayAttempt &attempt, const std::uint64_t now,
                                                                             const OperationId operation) const {
        using Response = Result<CloudSaveDeletionDispatch>;
        try {
            const auto checked = CheckAttempt(access, attempt, now, false);
            if (checked.HasError())
                return Response::Failure(checked.ErrorValue());
            const auto &intent = attempt.mutation.Intent();
            if (intent.upload || !intent.revision)
                return Response::Failure(MakeError(SaveErrors::OperationInvalid));
            if (now >= records_[checked.Value()].expires)
                return Response::Failure(MakeError(SaveErrors::OperationDeadlineExceeded));
            if (auto selected = CheckSelection(lifecycle, access, intent, {}); selected.HasError())
                return Response::Failure(selected.ErrorValue());
            auto owned = attempt;
            auto request = journal_->transport_->DispatchMutation(operation, owned.mutation);
            if (request.HasError())
                return Response::Failure(request.ErrorValue());
            return Response::Success({std::move(owned), std::move(request).Value()});
        } catch (const std::bad_alloc &) {
            return Response::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveReplayQueue::PublishConfirmed */
    Result<CloudSaveReplayRecord> CloudSaveReplayQueue::PublishConfirmed(const std::size_t index) {
        using Response = Result<Record>;
        if (records_[index].state != State::Confirmed) {
            auto next = records_;
            next[index].state = State::Confirmed;
            if (auto stored = Publish(std::move(next)); stored.HasError())
                return Response::Failure(stored.ErrorValue());
        }
        return Response::Success(records_[index]);
    }

    /** @copydoc CloudSaveReplayQueue::ConfirmUpload */
    Result<CloudSaveReplayRecord> CloudSaveReplayQueue::ConfirmUpload(SaveSlotLifecycle &lifecycle,
                                                                      const SaveNamespaceAccessRequest &access,
                                                                      const CloudSaveReplayAttempt &attempt, const std::uint64_t now) {
        using Response = Result<Record>;
        try {
            const auto checked = CheckAttempt(access, attempt, now, true);
            if (checked.HasError())
                return Response::Failure(checked.ErrorValue());
            const auto &transport = *journal_->transport_;
            const auto current = lifecycle.ReadCloudRevision(access, transport.scope_);
            if (current.HasError())
                return Response::Failure(current.ErrorValue());
            const auto &intent = attempt.mutation.Intent();
            const auto *selected = transport.FindUploadSelection(attempt.mutation, current.Value());
            if (!selected || selected->state != SaveCloudGenerationState::Clean || selected->lastConfirmed != intent.mutation ||
                !selected->object || !selected->object->revision)
                return Response::Failure(MakeError(SaveErrors::CloudMetadataStale));
            const auto key = transport.Key(intent.slot);
            if (key.HasError())
                return Response::Failure(key.ErrorValue());
            if (!std::ranges::equal(selected->object->key, key.Value().Bytes()) ||
                (intent.revision && std::ranges::equal(*selected->object->revision, intent.revision->Bytes())))
                return Response::Failure(MakeError(SaveErrors::CloudMetadataStale));
            return PublishConfirmed(checked.Value());
        } catch (const std::bad_alloc &) {
            return Response::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveReplayQueue::ConfirmDeletion */
    Result<CloudSaveReplayRecord> CloudSaveReplayQueue::ConfirmDeletion(
        const SaveNamespaceAccessRequest &access, const CloudSaveDeletionDispatch &dispatch,
        const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudMutationResult> &completion, const std::uint64_t now) {
        using Response = Result<Record>;
        try {
            const auto &attempt = dispatch.attempt_;
            const auto checked = CheckAttempt(access, attempt, now, true);
            if (checked.HasError())
                return Response::Failure(checked.ErrorValue());
            const auto evidence = journal_->transport_->CheckDeletion(attempt.mutation, dispatch.Request(), completion);
            if (evidence.HasError())
                return Response::Failure(evidence.ErrorValue());
            return PublishConfirmed(checked.Value());
        } catch (const std::bad_alloc &) {
            return Response::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveReplayQueue::Resolve */
    Result<CloudSaveReplayRecord> CloudSaveReplayQueue::Resolve(const SaveNamespaceAccessRequest &access,
                                                                const CloudSaveReplayAttempt &attempt, const std::uint64_t now,
                                                                const CloudSaveReplayOutcome outcome) {
        try {
            using Response = Result<Record>;
            const auto checked = CheckAttempt(access, attempt, now, false);
            if (checked.HasError())
                return Response::Failure(checked.ErrorValue());
            if (outcome > CloudSaveReplayOutcome::Unknown)
                return Response::Failure(MakeError(SaveErrors::OperationTransitionInvalid));
            auto next = records_;
            auto *row = &next[checked.Value()];
            switch (outcome) {
                case CloudSaveReplayOutcome::Confirmed:
                    return Response::Failure(MakeError(SaveErrors::OperationTransitionInvalid));
                case CloudSaveReplayOutcome::PermanentFailure:
                    row->state = State::Failed;
                    break;
                case CloudSaveReplayOutcome::Unknown:
                    return Response::Success(*row);
                case CloudSaveReplayOutcome::ProvenNotCommitted:
                    if (now >= row->expires)
                        row->state = State::Expired;
                    else if (row->attempts == row->maximumAttempts)
                        row->state = State::Failed;
                    else {
                        row->state = State::Pending;
                        row->due = RetryAt(*row, now);
                    }
                    break;
            }
            const auto result = *row;
            if (auto stored = Publish(std::move(next)); stored.HasError())
                return Response::Failure(stored.ErrorValue());
            return Response::Success(result);
        } catch (const std::bad_alloc &) {
            return Result<CloudSaveReplayRecord>::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveReplayQueue::Retire */
    Result<void> CloudSaveReplayQueue::Retire(const Record record, const std::uint64_t now) {
        try {
            auto next = records_;
            const auto row = std::ranges::find(next, record);
            if (row == next.end() || Active(*row))
                return Result<void>::Failure(MakeError(SaveErrors::OperationTransitionInvalid));
            if (row->state == State::Confirmed && now < row->expires) {
                const auto proof = journal_->Load(row->mutation);
                if (proof.HasError())
                    return Result<void>::Failure(proof.ErrorValue());
                if (!proof.Value() || !proof.Value()->Intent().upload)
                    return Result<void>::Failure(MakeError(SaveErrors::OperationTransitionInvalid));
            }
            next.erase(row);
            return Publish(std::move(next));
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
        }
    }
}  // namespace Horo::Application
