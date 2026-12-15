#include "Horo/Application/CloudSaveTransport.h"
#include "Horo/Runtime/Save/SaveSlotRecovery.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace Horo::Application {
    namespace {
        using namespace Runtime;
        using namespace PlatformServices;
        using Response = Result<SaveSlotLifecycleResult>;
        using Bytes = std::vector<std::uint8_t>;

        /** @brief Applies the same finite retention grant to either original. */
        bool ValidRetention(const CloudSaveConflictPolicy &policy) noexcept {
            return policy.maximumEntries != 0 && policy.maximumEntries <= MaximumSaveSlotRecoveryBackups &&
                   policy.maximumArchiveBytes != 0 && policy.maximumArchiveBytes <= MaximumCloudObjectPayloadBytes;
        }

        constexpr auto digestBytes = Sha256Digest{}.bytes.size();
        // Destination, local generation and archive hash, two-digest key, big-endian revision length, trailing checksum.
        constexpr auto fixedRecordBytes = 2 * SaveIdentityDetail::Bytes{}.size() + 4 * digestBytes + sizeof(std::uint16_t);

        /** @brief A retry must address the same destination even after restart or a local catalog revision change. */
        Result<SaveGameSlotId> ConflictSlot(const Sha256Digest &partition, const SaveGameSlotId slot, const SlotGenerationId generation,
                                            const std::string_view domain) {
            const std::array<std::span<const std::byte>, 4> parts{std::as_bytes(std::span{domain}),
                                                                  std::as_bytes(std::span{partition.bytes}),
                                                                  std::as_bytes(std::span{slot.Bytes()}),
                                                                  std::as_bytes(std::span{generation.Bytes()})};
            const auto digest = ComputeSha256Fragments(parts);
            SaveIdentityDetail::Bytes id{};
            std::ranges::copy_n(digest.bytes.begin(), id.size(), id.begin());
            return SaveGameSlotId::FromBytes(id);
        }

        /** @brief Stores byte-exact lineage and provider consent alongside the original, potentially signed archive. */
        Bytes ConflictRecord(const SaveGameSlotId destination, const SaveCloudGenerationRecord &local, const CloudObjectHead &remote,
                             const std::span<const std::byte> payload) {
            const auto revision = remote.revision.Bytes();
            Bytes record;
            record.reserve(fixedRecordBytes + revision.size() + payload.size());
            const auto append = [&record](const auto &bytes) {
                std::ranges::transform(bytes, std::back_inserter(record), [](const auto value) {
                    return static_cast<std::uint8_t>(value);
                });
            };
            append(destination.Bytes());
            append(local.generation.Bytes());
            append(local.archive.value.bytes);
            append(remote.key.Bytes());
            record.push_back(static_cast<std::uint8_t>(revision.size() >> 8U));
            record.push_back(static_cast<std::uint8_t>(revision.size()));
            append(revision);
            append(payload);
            append(ComputeSha256(std::as_bytes(std::span{record})).bytes);
            return record;
        }

        /** @brief Rejects damaged evidence before using its destination for collision detection. */
        bool IntactRecord(const std::span<const std::uint8_t> bytes) {
            if (bytes.size() <= fixedRecordBytes)
                return false;
            const auto body = bytes.first(bytes.size() - digestBytes);
            return std::ranges::equal(ComputeSha256(std::as_bytes(body)).bytes, bytes.last(digestBytes));
        }

        /** @brief Reuses exact evidence across retries. Occupied slots cannot acquire provenance retroactively. */
        Result<void> RetainConflict(const CloudSaveConflictPolicy &policy, const Sha256Digest &partition, const SaveGameSlotId destination,
                                    const bool occupied, const Bytes &record, const CancellationToken &cancellation) {
            const auto prefix = "conflicts/v1/" + FormatSha256(partition).substr(std::string_view{"sha256:"}.size()) + "/";
            const auto maximumBytes = fixedRecordBytes + MaximumCloudObjectAddressBytes + policy.maximumArchiveBytes;
            std::optional<std::string> available;
            for (std::size_t index = 0; index < policy.maximumEntries; ++index) {
                const auto name = prefix + std::to_string(index) + ".archive";
                const auto loaded = policy.storage.Load(name, maximumBytes, cancellation);
                if (loaded.HasError())
                    return Result<void>::Failure(loaded.ErrorValue());
                if (!loaded.Value()) {
                    if (!available)
                        available = name;
                    continue;
                }
                const auto &bytes = *loaded.Value();
                if (bytes == record)
                    return policy.storage.Store(name, record, cancellation);
                if (!IntactRecord(bytes))
                    return Result<void>::Failure(MakeError(SaveErrors::CloudMetadataInvalid));
                if (std::ranges::equal(std::span{bytes}.first(destination.Bytes().size()), destination.Bytes()))
                    return Result<void>::Failure(MakeError(SaveErrors::SlotGenerationConflict));
            }
            if (occupied)
                return Result<void>::Failure(MakeError(SaveErrors::SlotGenerationConflict));
            if (!available)
                return Result<void>::Failure(MakeError(FileStorageErrors::Capacity));
            return policy.storage.Store(*available, record, cancellation);
        }

        /** @brief Keeps the exact original bytes before applying a verified descendant under the ordinary catalog gate. */
        Result<void> RetainLocal(SaveSlotLifecycle &lifecycle, const SaveSlotLifecycleTarget &target,
                                 const SaveCloudRevisionSnapshot &expected, const CloudObjectHead &remote,
                                 const CloudSaveConflictPolicy &policy, const Sha256Digest &partition,
                                 const CancellationToken &cancellation) {
            if (!ValidRetention(policy))
                return Result<void>::Failure(MakeError(FileStorageErrors::Capacity));
            const auto &records = expected.Metadata().records;
            const auto local = std::ranges::find(records, target.address.slot, &SaveCloudGenerationRecord::slot);
            if (local == records.end())
                return Result<void>::Failure(MakeError(SaveErrors::CloudMetadataStale));
            auto original = lifecycle.ExportVerified(target, policy.maximumArchiveBytes, cancellation);
            if (original.HasError())
                return Result<void>::Failure(original.ErrorValue());
            const auto identity = ConflictSlot(partition, local->slot, local->generation, "horo.cloud-save.local-backup.v1");
            if (identity.HasError())
                return Result<void>::Failure(identity.ErrorValue());
            try {
                const auto bytes = ConflictRecord(identity.Value(), *local, remote, *original.Value().archive.bytes);
                return RetainConflict(policy, partition, identity.Value(), false, bytes, cancellation);
            } catch (const std::bad_alloc &) {
                return Result<void>::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
            }
        }

        /** @brief Confirms a previous import by its verified contents, never by its name or slot ID alone. */
        bool MatchesCopy(const ValidatedSaveArchive &source, const ValidatedSaveArchive &copy) {
            auto rebound = source.Header();
            rebound.slot = copy.Header().slot;
            rebound.slotGeneration = copy.Header().slotGeneration;
            rebound.parentGeneration.reset();
            const auto original = source.Directory().Entries();
            const auto retained = copy.Directory().Entries();
            if (rebound != copy.Header() || source.Manifest() != copy.Manifest() || original.size() != retained.size())
                return false;
            for (std::size_t i = 0; i < original.size(); ++i) {
                auto entry = original[i];
                entry.offset = retained[i].offset;
                if (entry != retained[i] || !std::ranges::equal(source.Payload().subspan(original[i].offset, entry.storedByteLength),
                                                                copy.Payload().subspan(entry.offset, entry.storedByteLength)))
                    return false;
            }
            return true;
        }

        /** @brief A durable prior copy may be acknowledged only while it is still independently readable. */
        Response ExistingCopy(SaveSlotLifecycle &lifecycle, const SaveSlotLifecycleTarget &target, const CloudBlobReadResult &read,
                              const CancellationToken &cancellation) {
            auto verified = lifecycle.ExportVerified(target, MaximumCloudObjectPayloadBytes, cancellation);
            if (verified.HasError())
                return Response::Failure(verified.ErrorValue());
            const SaveArchiveReader reader;
            const auto source = reader.Read(read.bytes.Bytes());
            if (source.HasError())
                return Response::Failure(source.ErrorValue());
            const auto copy = reader.Read(verified.Value().archive.bytes);
            if (copy.HasError())
                return Response::Failure(copy.ErrorValue());
            if (!MatchesCopy(source.Value(), copy.Value()))
                return Response::Failure(MakeError(SaveErrors::SlotGenerationConflict));
            if (cancellation.IsCancellationRequested())
                return Response::Failure(MakeError(SaveErrors::OperationCancelled));
            return Response::Success({.catalogRevision = target.catalogRevision, .entry = std::move(verified).Value().entry});
        }
    }  // namespace

    /** @copydoc CloudSaveTransport::KeepBothDownload */
    Result<Runtime::SaveSlotLifecycleResult> CloudSaveTransport::KeepBothDownload(
        SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download, const PlatformRequestSnapshot<CloudBlobReadResult> &completion,
        const SaveSlotLifecycleTarget &target, const SaveCloudRevisionSnapshot &expected, const CloudSaveConflictPolicy &policy,
        const CancellationToken &cancellation) const {
        if (!download.revision_)
            return Response::Failure(MakeError(SaveErrors::StoragePermissionDenied));
        const auto compared = InspectDownload(lifecycle, download, completion, target, expected, cancellation);
        if (compared.HasError())
            return Response::Failure(compared.ErrorValue());
        const auto &conflict = compared.Value();
        if (conflict.relation != SaveCloudHeadRelation::Diverged && conflict.relation != SaveCloudHeadRelation::Unproven &&
            conflict.relation != SaveCloudHeadRelation::EquivalentState)
            return Response::Failure(MakeError(SaveErrors::SlotCommitGenerationStale));

        return PreserveDownload(lifecycle, download, completion, target, expected, conflict, policy, cancellation);
    }

    /** @copydoc CloudSaveTransport::PreserveDownload */
    Result<Runtime::SaveSlotLifecycleResult> CloudSaveTransport::PreserveDownload(
        SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download, const PlatformRequestSnapshot<CloudBlobReadResult> &completion,
        const SaveSlotLifecycleTarget &target, const SaveCloudRevisionSnapshot &expected, const SaveCloudConflictSnapshot &conflict,
        const CloudSaveConflictPolicy &policy, const CancellationToken &cancellation) const {
        if (!ValidRetention(policy))
            return Response::Failure(MakeError(FileStorageErrors::Capacity));
        if (auto display = ValidateSaveSlotDisplayMetadata(policy.display); display.HasError())
            return Response::Failure(display.ErrorValue());
        // Inspection authenticated this exact immutable terminal observation under the selected account and slot.
        const auto &read = *completion.terminal->Value();
        if (read.bytes.Bytes().size() > policy.maximumArchiveBytes)
            return Response::Failure(MakeError(FileStorageErrors::Capacity));
        const auto slot = ConflictSlot(journalPartition_, conflict.slot, conflict.remoteGeneration, "horo.cloud-save.conflict.v1");
        if (slot.HasError() || slot.Value() == conflict.slot)
            return Response::Failure(MakeError(SaveErrors::SlotGenerationConflict));
        try {
            const auto &records = expected.Metadata().records;
            const auto local = std::ranges::find(records, conflict.slot, &SaveCloudGenerationRecord::slot);
            if (local == records.end())
                return Response::Failure(MakeError(SaveErrors::CloudMetadataStale));
            const auto existing = std::ranges::find(records, slot.Value(), &SaveCloudGenerationRecord::slot);
            const auto retained = RetainConflict(policy, journalPartition_, slot.Value(), existing != records.end(),
                                                 ConflictRecord(slot.Value(), *local, read.head, read.bytes.Bytes()), cancellation);
            if (retained.HasError())
                return Response::Failure(retained.ErrorValue());
            SaveSlotLifecycleTarget destination{{target.address.namespaceAccess, slot.Value()}, conflict.catalogRevision, {}};
            if (existing != records.end()) {
                destination.generation = existing->generation;
                return ExistingCopy(lifecycle, destination, read, cancellation);
            }
            return ImportDownload(lifecycle, download, completion, {destination, policy.sourceScope, policy.display}, cancellation);
        } catch (const std::bad_alloc &) {
            return Response::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveTransport::ReviewConflict */
    Result<CloudSaveConflictReview> CloudSaveTransport::ReviewConflict(SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download,
                                                                       const PlatformRequestSnapshot<CloudBlobReadResult> &completion,
                                                                       const SaveSlotLifecycleTarget &target,
                                                                       const SaveCloudRevisionSnapshot &expected,
                                                                       const CancellationToken &cancellation) const {
        using Review = Result<CloudSaveConflictReview>;
        const auto inspected = InspectDownload(lifecycle, download, completion, target, expected, cancellation);
        if (inspected.HasError())
            return Review::Failure(inspected.ErrorValue());
        if (inspected.Value().relation == SaveCloudHeadRelation::IntegrityMismatch)
            return Review::Failure(WrapError(SaveErrors::CloudArchiveRejected, MakeError(SaveErrors::ArchiveContentHashMismatch)));
        try {
            const auto &read = *completion.terminal->Value();
            return Review::Success({inspected.Value(), target, expected, subject_, read.head.revision, ComputeSha256(read.bytes.Bytes())});
        } catch (const std::bad_alloc &) {
            return Review::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveTransport::BeginResolution */
    Result<CloudSaveConflictTransaction> CloudSaveTransport::BeginResolution(const OperationId operation,
                                                                             const CloudSaveConflictCommand &command,
                                                                             const std::uint64_t maximumBytes) const {
        using Transaction = Result<CloudSaveConflictTransaction>;
        using Strategy = CloudSaveConflictStrategy;
        using Choice = CloudSaveConflictChoice;
        if (command.valueless_by_exception())
            return Transaction::Failure(MakeError(SaveErrors::OperationInvalid));
        const auto &review = std::visit([](const auto &decision) -> const auto & {
            return decision.reviewed;
        }, command);
        if (!review.revision_.IsValid() || review.subject_ != subject_ || !OwnsAccess(review.local_.address.namespaceAccess) ||
            review.expected_.Metadata().scope != scope_)
            return Transaction::Failure(MakeError(SaveErrors::CloudMetadataStale));
        Strategy strategy{};
        Choice choice{Choice::Defer};
        if (const auto *manual = std::get_if<CloudSaveManualConfirmation>(&command)) {
            strategy = Strategy::Manual;
            choice = manual->choice;
        } else if (const auto *project = std::get_if<CloudSaveProjectDecision>(&command)) {
            strategy = Strategy::Project;
            choice = project->choice;
        } else {
            strategy = std::get<CloudSaveAutomaticDecision>(command).strategy;
            if (strategy == Strategy::PreferLocal)
                choice = Choice::KeepLocal;
            else if (strategy == Strategy::PreferCloud)
                choice = Choice::KeepRemote;
            else if (strategy == Strategy::MostRecent) {
                if (review.comparison_.relation == SaveCloudHeadRelation::RemoteAhead)
                    choice = Choice::KeepRemote;
                else if (review.comparison_.relation == SaveCloudHeadRelation::LocalAhead)
                    choice = Choice::KeepLocal;
            } else {
                return Transaction::Failure(MakeError(SaveErrors::OperationInvalid));
            }
        }
        if (choice > Choice::KeepRemote)
            return Transaction::Failure(MakeError(SaveErrors::OperationInvalid));
        try {
            auto captured = review;
            auto checked = DownloadRevision(operation, review.comparison_.slot, review.revision_, maximumBytes);
            if (checked.HasError())
                return Transaction::Failure(checked.ErrorValue());
            return Transaction::Success({std::move(captured), strategy, choice, std::move(checked).Value()});
        } catch (const std::bad_alloc &) {
            return Transaction::Failure(MakeError(SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveTransport::ResolveConflict */
    Result<CloudSaveConflictResult> CloudSaveTransport::ResolveConflict(SaveSlotLifecycle &lifecycle,
                                                                        const CloudSaveConflictTransaction &transaction,
                                                                        const PlatformRequestSnapshot<CloudBlobReadResult> &completion,
                                                                        const CloudSaveConflictPolicy &policy,
                                                                        const CancellationToken &cancellation) const {
        using Resolution = Result<CloudSaveConflictResult>;
        using Choice = CloudSaveConflictChoice;
        using Outcome = CloudSaveConflictOutcome;
        const auto &review = transaction.review_;
        const auto &download = transaction.download_;
        if (!review.revision_.IsValid() || download.revision_ != review.revision_)
            return Resolution::Failure(MakeError(SaveErrors::CloudMetadataStale));
        const auto &local = review.local_;
        const auto &expected = review.expected_;
        const auto inspected = InspectDownload(lifecycle, download, completion, local, expected, cancellation);
        if (inspected.HasError())
            return Resolution::Failure(inspected.ErrorValue());
        const auto &current = inspected.Value();
        const auto &read = *completion.terminal->Value();
        if (current.remoteGeneration != review.comparison_.remoteGeneration || current.relation != review.comparison_.relation ||
            ComputeSha256(read.bytes.Bytes()) != review.payload_)
            return Resolution::Failure(MakeError(CloudObjectErrors::IntegrityMismatch));

        CloudSaveConflictResult result{transaction.strategy_, transaction.choice_, current.relation, Outcome::Deferred};
        if (current.relation == SaveCloudHeadRelation::SamePublication) {
            result.outcome = Outcome::AlreadyIdentical;
            result.preferred = current.slot;
            return Resolution::Success(std::move(result));
        }
        if (current.relation == SaveCloudHeadRelation::EquivalentState && result.strategy != CloudSaveConflictStrategy::Manual &&
            result.strategy != CloudSaveConflictStrategy::Project) {
            result.outcome = Outcome::EquivalentGameplayUnresolved;
            return Resolution::Success(std::move(result));
        }
        if (result.choice == Choice::Defer) {
            if (result.strategy == CloudSaveConflictStrategy::MostRecent)
                result.outcome = Outcome::IncomparableHistory;
            return Resolution::Success(std::move(result));
        }
        if (result.choice == Choice::KeepLocal && current.relation == SaveCloudHeadRelation::LocalAhead) {
            result.outcome = Outcome::LocalUploadPending;
            result.preferred = current.slot;
            return Resolution::Success(std::move(result));
        }
        if (result.choice == Choice::KeepRemote && current.relation == SaveCloudHeadRelation::RemoteAhead) {
            const auto backup = RetainLocal(lifecycle, local, expected, read.head, policy, journalPartition_, cancellation);
            if (backup.HasError())
                return Resolution::Failure(backup.ErrorValue());
            auto applied = ApplyDownload(lifecycle, download, completion, local, expected, cancellation);
            if (applied.HasError())
                return Resolution::Failure(applied.ErrorValue());
            result.publication = std::move(applied).Value();
            result.preferred = current.slot;
            result.outcome = Outcome::RemoteApplied;
            return Resolution::Success(std::move(result));
        }
        // A policy preference is not lineage proof. Preserve an independently playable copy without replacing either original.
        auto copy = PreserveDownload(lifecycle, download, completion, local, expected, current, policy, cancellation);
        if (copy.HasError())
            return Resolution::Failure(copy.ErrorValue());
        result.publication = std::move(copy).Value();
        result.outcome = result.choice == Choice::KeepBoth ? Outcome::BothPreserved : Outcome::PreferredCopyUnresolved;
        if (result.choice == Choice::KeepLocal)
            result.preferred = current.slot;
        else if (result.choice == Choice::KeepRemote)
            result.preferred = result.publication->entry->publication.slot;
        return Resolution::Success(std::move(result));
    }
}  // namespace Horo::Application
