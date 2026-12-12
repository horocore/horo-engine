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

        constexpr std::string_view conflictDomain = "horo.cloud-save.conflict.v1";
        constexpr auto digestBytes = Sha256Digest{}.bytes.size();
        // Destination, local generation and archive hash, two-digest key, big-endian revision length, trailing checksum.
        constexpr auto fixedRecordBytes = 2 * SaveIdentityDetail::Bytes{}.size() + 4 * digestBytes + sizeof(std::uint16_t);

        /** @brief A retry must address the same destination even after restart or a local catalog revision change. */
        Result<SaveGameSlotId> ConflictSlot(const Sha256Digest &partition, const SaveCloudConflictSnapshot &conflict) {
            const std::array<std::span<const std::byte>, 4> parts{
                std::as_bytes(std::span{conflictDomain}), std::as_bytes(std::span{partition.bytes}),
                std::as_bytes(std::span{conflict.slot.Bytes()}), std::as_bytes(std::span{conflict.remoteGeneration.Bytes()})};
            const auto digest = ComputeSha256Fragments(parts);
            SaveIdentityDetail::Bytes id{};
            std::ranges::copy_n(digest.bytes.begin(), id.size(), id.begin());
            return SaveGameSlotId::FromBytes(id);
        }

        /** @brief Stores byte-exact lineage and provider consent alongside the original, potentially signed archive. */
        Bytes ConflictRecord(const SaveGameSlotId destination, const SaveCloudGenerationRecord &local,
                             const CloudBlobReadResult &read) {
            const auto revision = read.head.revision.Bytes();
            const auto payload = read.bytes.Bytes();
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
            append(read.head.key.Bytes());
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
        Result<void> RetainConflict(const CloudSaveConflictPolicy &policy, const Sha256Digest &partition,
                                    const SaveGameSlotId destination, const bool occupied, const Bytes &record,
                                    const CancellationToken &cancellation) {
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
                if (entry != retained[i] ||
                    !std::ranges::equal(source.Payload().subspan(original[i].offset, entry.storedByteLength),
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
    }

    /** @copydoc CloudSaveTransport::KeepBothDownload */
    Result<Runtime::SaveSlotLifecycleResult> CloudSaveTransport::KeepBothDownload(
        SaveSlotLifecycle &lifecycle, const CloudSaveDownload &download, const PlatformRequestSnapshot<CloudBlobReadResult> &completion,
        const SaveSlotLifecycleTarget &target, const SaveCloudRevisionSnapshot &expected,
        const CloudSaveConflictPolicy &policy, const CancellationToken &cancellation) const {
        if (!download.revision_)
            return Response::Failure(MakeError(SaveErrors::StoragePermissionDenied));
        if (policy.maximumEntries == 0 || policy.maximumEntries > MaximumSaveSlotRecoveryBackups ||
            policy.maximumArchiveBytes == 0 || policy.maximumArchiveBytes > MaximumCloudObjectPayloadBytes)
            return Response::Failure(MakeError(FileStorageErrors::Capacity));
        if (auto display = ValidateSaveSlotDisplayMetadata(policy.display); display.HasError())
            return Response::Failure(display.ErrorValue());
        const auto compared = InspectDownload(lifecycle, download, completion, target, expected, cancellation);
        if (compared.HasError())
            return Response::Failure(compared.ErrorValue());
        const auto &conflict = compared.Value();
        if (conflict.relation != SaveCloudHeadRelation::Diverged && conflict.relation != SaveCloudHeadRelation::Unproven &&
            conflict.relation != SaveCloudHeadRelation::EquivalentState)
            return Response::Failure(MakeError(SaveErrors::SlotCommitGenerationStale));

        // Inspection authenticated this exact immutable terminal observation under the selected account and slot.
        const auto &read = *completion.terminal->Value();
        if (read.bytes.Bytes().size() > policy.maximumArchiveBytes)
            return Response::Failure(MakeError(FileStorageErrors::Capacity));
        const auto slot = ConflictSlot(journalPartition_, conflict);
        if (slot.HasError() || slot.Value() == conflict.slot)
            return Response::Failure(MakeError(SaveErrors::SlotGenerationConflict));
        try {
            const auto &records = expected.Metadata().records;
            const auto local = std::ranges::find(records, conflict.slot, &SaveCloudGenerationRecord::slot);
            if (local == records.end())
                return Response::Failure(MakeError(SaveErrors::CloudMetadataStale));
            const auto existing = std::ranges::find(records, slot.Value(), &SaveCloudGenerationRecord::slot);
            const auto retained = RetainConflict(policy, journalPartition_, slot.Value(), existing != records.end(),
                                                 ConflictRecord(slot.Value(), *local, read), cancellation);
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
}
