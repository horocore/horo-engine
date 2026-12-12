#include "Horo/Runtime/Save/SaveDeltaSnapshot.h"

#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <array>
#include <map>
#include <new>
#include <utility>

namespace Horo::Runtime {
    namespace {
        using Layout = std::vector<SaveSceneCanonicalLayoutEntry>;
        using Records = std::map<SaveRecordId, SaveSceneCanonicalRecord>;
        using State = Result<CanonicalEncodedValue>;

        /** @brief Compares publication facts only. Catalog reclassification and timestamps never establish ancestry. */
        bool SamePublication(const SaveSlotPublicationMetadata &left, const SaveSlotPublicationMetadata &right) {
            return left.slot == right.slot && left.generation == right.generation && left.baseScene == right.baseScene &&
                   left.productCompatibility == right.productCompatibility && left.saveSchema == right.saveSchema &&
                   left.archiveContent == right.archiveContent && left.canonicalState == right.canonicalState;
        }

        /** @brief Checks the independently pinned catalog entry before decoding any canonical payload. */
        Result<Layout> Admit(SaveDeltaSource source, std::uint64_t maximumBytes) {
            const auto &publication = source.publication;
            const auto &archive = source.archive;
            const auto &header = archive.Header();
            if (auto valid = ValidateSaveSlotPublicationMetadata(publication); valid.HasError())
                return Result<Layout>::Failure(valid.ErrorValue());
            if (header.slot != publication.slot || header.slotGeneration != publication.generation ||
                header.baseScene != publication.baseScene || header.productCompatibility != publication.productCompatibility ||
                archive.Manifest().saveSchemaVersion != publication.saveSchema)
                return Result<Layout>::Failure(MakeError(SaveErrors::SlotCommitGenerationStale));
            if (archive.Integrity().archiveContent != publication.archiveContent)
                return Result<Layout>::Failure(MakeError(SaveErrors::ArchiveContentHashMismatch));
            if (archive.Manifest().canonicalState != publication.canonicalState)
                return Result<Layout>::Failure(MakeError(SaveErrors::CanonicalStateHashMismatch));
            return ValidateSaveSceneCanonicalArchive(archive, maximumBytes);
        }

        /** @brief Owner/schema inventory changes require a fresh full baseline, even if payload bytes are identical. */
        bool Compatible(const ValidatedSaveArchive &base, const ValidatedSaveArchive &next) {
            const auto &a = base.Header();
            const auto &b = next.Header();
            return a.product == b.product && a.environment == b.environment && a.user == b.user && a.profile == b.profile &&
                   a.project == b.project && a.world == b.world && a.baseScene == b.baseScene && a.featureFlags == b.featureFlags &&
                   a.productCompatibility == b.productCompatibility &&
                   base.Manifest().saveSchemaVersion == next.Manifest().saveSchemaVersion &&
                   std::ranges::equal(base.Manifest().participants, next.Manifest().participants,
                                      [](const SaveManifestParticipant &left, const SaveManifestParticipant &right) {
                return left.participant == right.participant && left.schemaVersion == right.schemaVersion &&
                       left.required == right.required;
            });
        }

        /** @brief Reads only the exact interval proven by the production directory. */
        std::span<const std::byte> Stored(const ValidatedSaveArchive &archive, const SaveChunkDirectoryEntry &entry) {
            return archive.Payload().subspan(static_cast<std::size_t>(entry.offset), static_cast<std::size_t>(entry.storedByteLength));
        }

        /** @brief Known records compare decoded identity. Opaque schema 2 tuples also include their exact storage frame. */
        bool Equivalent(const ValidatedSaveArchive &base, const SaveChunkDirectoryEntry &oldEntry, const ValidatedSaveArchive &next,
                        const SaveChunkDirectoryEntry &entry, SaveSceneCanonicalRepresentation representation) {
            if (entry.owner != oldEntry.owner || entry.decodedHash != oldEntry.decodedHash ||
                entry.decodedByteLength != oldEntry.decodedByteLength)
                return false;
            return representation == SaveSceneCanonicalRepresentation::Known ||
                   (entry.codec == oldEntry.codec && entry.alignment == oldEntry.alignment &&
                    std::ranges::equal(Stored(base, oldEntry), Stored(next, entry)));
        }

        /** @brief Detaches one replacement. No reader storage or participant lease escapes the call. */
        Result<SaveDeltaRecord> ReadRecord(const ValidatedSaveArchive &archive, const SaveChunkDirectoryEntry &entry,
                                           SaveSceneCanonicalRepresentation representation) {
            if (representation == SaveSceneCanonicalRepresentation::Opaque) {
                const auto bytes = Stored(archive, entry);
                auto frame = entry;
                frame.offset = 0;
                return Result<SaveDeltaRecord>::Success({entry.record, {bytes.begin(), bytes.end()}, std::move(frame)});
            }
            auto decoded = archive.SelectChunk(entry.record);
            if (decoded.HasError())
                return Result<SaveDeltaRecord>::Failure(decoded.ErrorValue());
            if (!decoded.Value())
                return Result<SaveDeltaRecord>::Failure(MakeError(SaveErrors::RestoreParticipantIncomplete));
            return Result<SaveDeltaRecord>::Success({entry.record, *std::move(decoded).Value(), std::nullopt});
        }

        /** @brief Borrows a detached replacement for the duration of a single materialization. */
        SaveSceneCanonicalRecord View(const SaveDeltaRecord &record) {
            if (!record.opaque)
                return {record.record, std::span<const std::byte>{record.bytes}};
            const auto &frame = *record.opaque;
            return {record.record, SaveSceneCanonicalOpaque{frame.codec, frame.storedByteLength, frame.decodedByteLength, frame.alignment,
                                                            frame.decodedHash, record.bytes}};
        }

        /** @brief Restores participant order from the sealed head inventory, then verifies the complete canonical stream. */
        State Encode(const SaveArchiveHeader &header, const SaveGameManifest &manifest, const Records &records,
                     std::uint64_t maximumBytes) {
            std::vector<SaveSceneCanonicalRecord> ordered;
            ordered.reserve(records.size());
            std::vector<SaveSceneCanonicalParticipant> owners;
            owners.reserve(manifest.participants.size());
            for (const auto &owner : manifest.participants) {
                const auto start = ordered.size();
                if (owner.chunks.size() > records.size() - start)
                    return State::Failure(MakeError(SaveErrors::RestoreParticipantIncomplete));
                for (const auto id : owner.chunks) {
                    const auto found = records.find(id);
                    if (found == records.end())
                        return State::Failure(MakeError(SaveErrors::RestoreParticipantIncomplete));
                    ordered.push_back(found->second);
                }
                owners.push_back({owner.participant, owner.schemaVersion, std::span{ordered}.subspan(start)});
            }
            if (ordered.size() != records.size())
                return State::Failure(MakeError(SaveErrors::RestoreParticipantInvalid));
            auto encoded = EncodeSaveSceneCanonicalState(header, owners, maximumBytes);
            if (encoded.HasValue() && ComputeCanonicalStateHash(encoded.Value().Bytes()) != manifest.canonicalState)
                return State::Failure(MakeError(SaveErrors::CanonicalStateHashMismatch));
            return encoded;
        }

        /** @brief Checks the complete route and charges all replacements before allocating baseline storage. */
        Result<std::uint64_t> Preflight(SaveDeltaSource base, std::span<const SaveDeltaSnapshot> chain,
                                        const SaveSlotPublicationMetadata &expected, const SaveDeltaPolicy &policy) {
            using Budget = Result<std::uint64_t>;
            constexpr SaveDeltaPolicy limits;
            if (chain.size() > policy.maximumDepth || policy.maximumDepth > limits.maximumDepth || policy.maximumCanonicalBytes == 0 ||
                policy.maximumCanonicalBytes > limits.maximumCanonicalBytes || policy.maximumReplayBytes == 0 ||
                policy.maximumReplayBytes > limits.maximumReplayBytes)
                return Budget::Failure(MakeError(SaveErrors::CanonicalCodecLimitExceeded));
            auto remaining = policy.maximumReplayBytes;
            std::array<SlotGenerationId, limits.maximumDepth + 2> visited{};
            visited[0] = base.archive.Header().parentGeneration.value_or(SlotGenerationId{});
            visited[1] = base.publication.generation;
            std::size_t count = 2;
            const auto *current = &base.publication;
            for (const auto &edge : chain) {
                if (!edge.IsValid() || !SamePublication(*current, edge.Base()) ||
                    std::ranges::find(visited, edge.Target().generation) != visited.end())
                    return Budget::Failure(MakeError(SaveErrors::SlotGenerationConflict));
                visited[count++] = edge.Target().generation;
                for (const auto &record : edge.Replacements()) {
                    if (record.bytes.size() > remaining)
                        return Budget::Failure(MakeError(SaveErrors::CanonicalCodecLimitExceeded));
                    remaining -= record.bytes.size();
                }
                current = &edge.Target();
            }
            if (!SamePublication(*current, expected))
                return Budget::Failure(MakeError(SaveErrors::SlotCommitGenerationStale));
            return Budget::Success(remaining);
        }

        /** @brief Keeps baseline ownership separate from the borrowed view so later replacements never copy whole snapshots. */
        State Replay(SaveDeltaSource base, std::span<const SaveDeltaSnapshot> chain, const SaveGameManifest &manifest,
                     std::uint64_t maximumBytes, std::uint64_t remaining) {
            auto layout = Admit(base, maximumBytes);
            if (layout.HasError())
                return State::Failure(layout.ErrorValue());
            const auto entries = base.archive.Directory().Entries();
            for (std::size_t i = 0; i < entries.size(); ++i) {
                const auto &entry = entries[i];
                const auto tag = layout.Value()[i].representation;
                const auto size = tag == SaveSceneCanonicalRepresentation::Known ? entry.decodedByteLength : entry.storedByteLength;
                if (size > remaining)
                    return State::Failure(MakeError(SaveErrors::CanonicalCodecLimitExceeded));
                remaining -= size;
            }
            std::vector<SaveDeltaRecord> storage;
            storage.reserve(entries.size());
            Records records;
            for (std::size_t i = 0; i < entries.size(); ++i) {
                const auto &entry = entries[i];
                auto record = ReadRecord(base.archive, entry, layout.Value()[i].representation);
                if (record.HasError())
                    return State::Failure(record.ErrorValue());
                storage.push_back(std::move(record).Value());
                records.emplace(entry.record, View(storage.back()));
            }
            for (const auto &edge : chain) {
                for (const auto id : edge.Tombstones())
                    if (records.erase(id) != 1)
                        return State::Failure(MakeError(SaveErrors::RestoreParticipantIncomplete));
                for (const auto &record : edge.Replacements())
                    records.insert_or_assign(record.record, View(record));
            }
            return Encode(base.archive.Header(), manifest, records, maximumBytes);
        }
    }  // namespace

    /** @copydoc SaveDeltaSnapshot::Build */
    Result<SaveDeltaSnapshot> SaveDeltaSnapshot::Build(SaveDeltaSource base, SaveDeltaSource next) {
        using Edge = Result<SaveDeltaSnapshot>;
        try {
            if (auto valid = ValidateSaveSlotPublicationReplacement(base.publication, next.publication); valid.HasError())
                return Edge::Failure(valid.ErrorValue());
            if (next.archive.Header().parentGeneration != base.publication.generation ||
                base.archive.Header().parentGeneration == next.publication.generation)
                return Edge::Failure(MakeError(SaveErrors::SlotGenerationConflict));
            if (!Compatible(base.archive, next.archive))
                return Edge::Failure(MakeError(SaveErrors::MigrationSourceUnsupported));
            auto before = Admit(base, SaveDeltaPolicy{}.maximumCanonicalBytes);
            if (before.HasError())
                return Edge::Failure(before.ErrorValue());
            auto after = Admit(next, SaveDeltaPolicy{}.maximumCanonicalBytes);
            if (after.HasError())
                return Edge::Failure(after.ErrorValue());

            SaveDeltaSnapshot delta;
            delta.base_ = base.publication;
            delta.target_ = next.publication;
            delta.manifest_ = next.archive.Manifest();
            const auto old = base.archive.Directory().Entries();
            const auto entries = next.archive.Directory().Entries();
            std::size_t cursor = 0;
            for (std::size_t i = 0; i < entries.size(); ++i) {
                const auto &entry = entries[i];
                while (cursor < old.size() && old[cursor].record < entry.record)
                    delta.tombstones_.push_back(old[cursor++].record);
                const auto tag = after.Value()[i].representation;
                if (cursor < old.size() && old[cursor].record == entry.record) {
                    const auto index = cursor++;
                    if (before.Value()[index].representation == tag && Equivalent(base.archive, old[index], next.archive, entry, tag))
                        continue;
                }
                auto record = ReadRecord(next.archive, entry, tag);
                if (record.HasError())
                    return Edge::Failure(record.ErrorValue());
                delta.replacements_.push_back(std::move(record).Value());
            }
            while (cursor < old.size())
                delta.tombstones_.push_back(old[cursor++].record);
            return Edge::Success(std::move(delta));
        } catch (const std::bad_alloc &) {
            return Edge::Failure(MakeError(SaveErrors::ArchiveAllocationFailed));
        }
    }

    /** @copydoc SaveDeltaSnapshot::Materialize */
    SaveDeltaMaterialization SaveDeltaSnapshot::Materialize(SaveDeltaSource base, std::span<const SaveDeltaSnapshot> chain,
                                                            const SaveSlotPublicationMetadata &expected, const SaveDeltaPolicy &policy) {
        try {
            if (policy.onFailure != SaveDeltaRecovery::RequestFullSnapshot && policy.onFailure != SaveDeltaRecovery::Reject)
                return {State::Failure(MakeError(SaveErrors::CanonicalCodecConfigurationInvalid)), SaveDeltaRecovery::Reject};
            const auto budget = Preflight(base, chain, expected, policy);
            if (budget.HasError())
                return {State::Failure(budget.ErrorValue()), policy.onFailure};
            const auto &manifest = chain.empty() ? base.archive.Manifest() : chain.back().manifest_;
            auto state = Replay(base, chain, manifest, policy.maximumCanonicalBytes, budget.Value());
            if (state.HasError())
                return {std::move(state), policy.onFailure};
            return {std::move(state), std::nullopt};
        } catch (const std::bad_alloc &) {
            return {State::Failure(MakeError(SaveErrors::ArchiveAllocationFailed)), policy.onFailure};
        }
    }

    namespace {
        /** @brief Pins one independently stored copy to the publication selected by ancestry, never by scan order. */
        struct SelectedReplica final {
            const SaveSlotPublicationMetadata *publication;
            const SaveDeltaReplica *replica;
        };

        using Selection = Result<std::vector<SelectedReplica>>;

        /** @brief Bounds every observation and copied byte before running a reader or provider. */
        Selection SelectReplicas(SaveDeltaSource base, std::span<const SaveDeltaSnapshot> chain, SaveDeltaRepositoryView view,
                                 std::span<const SaveDeltaReplica> replicas, const SaveDeltaMaintenancePolicy &policy) {
            constexpr auto depth = SaveDeltaPolicy{}.maximumDepth;
            if (chain.size() > depth || policy.keepPrevious > depth || view.holds.size() > chain.size() + 1 ||
                replicas.size() > chain.size() + 1 || policy.maximumBackupBytes == 0 ||
                policy.maximumBackupBytes > SaveDeltaMaintenancePolicy{}.maximumBackupBytes)
                return Selection::Failure(MakeError(SaveErrors::StoragePolicyInvalid));
            if (const auto valid = ValidateSaveSlotPublicationMetadata(view.active); valid.HasError())
                return Selection::Failure(valid.ErrorValue());
            const auto &head = chain.empty() ? base.publication : chain.back().Target();
            if (!SamePublication(head, view.active))
                return Selection::Failure(MakeError(SaveErrors::SlotCommitGenerationStale));

            std::vector<SelectedReplica> selected;
            auto remaining = policy.maximumBackupBytes;
            std::size_t matchedHolds{};
            for (std::size_t age = 0; age <= chain.size(); ++age) {
                const auto &entry = age == chain.size() ? base.publication : chain[chain.size() - age - 1].Target();
                const bool held = std::ranges::find(view.holds, entry.generation) != view.holds.end();
                if (held)
                    ++matchedHolds;
                if (!held && age > policy.keepPrevious)
                    continue;
                const auto replica = std::ranges::find(replicas, entry.generation, &SaveDeltaReplica::generation);
                if (replica == replicas.end() || replica->bytes.empty())
                    return Selection::Failure(MakeError(SaveErrors::RestoreParticipantIncomplete));
                if (replica->bytes.size() > remaining)
                    return Selection::Failure(MakeError(SaveErrors::StorageQuotaExceeded));
                remaining -= replica->bytes.size();
                selected.push_back({age == 0 ? &view.active : &entry, &*replica});
            }
            if (selected.size() != replicas.size() || matchedHolds != view.holds.size())
                return Selection::Failure(MakeError(SaveErrors::SlotGenerationConflict));
            return Selection::Success(std::move(selected));
        }

        /** @brief Reads the actual independent copy, including its signature, with no fallback to the original chain. */
        Result<SaveDeltaBackup> Drill(const SelectedReplica &selected, const SaveSignatureAdmission &signature, SaveDeltaPolicy &budget,
                                      std::span<const std::byte> expectedHead) {
            using Backup = Result<SaveDeltaBackup>;
            const auto bytes = selected.replica->bytes;
            SaveDeltaBackup backup{*selected.publication, {bytes.begin(), bytes.end()}};
            const auto archive = signature.Admit(backup.bytes, SaveArchiveReader{}, bytes.size());
            if (archive.HasError())
                return Backup::Failure(archive.ErrorValue());
            // These are archive facts, unlike catalog-only reclassification or cloud status.
            const auto &header = archive.Value().Header();
            if (header.capturedAtUnixMilliseconds != backup.publication.savedAtUnixMilliseconds ||
                header.playTimeNanoseconds != backup.publication.playTimeNanoseconds ||
                header.projectBuildId != backup.publication.projectBuildId)
                return Backup::Failure(MakeError(SaveErrors::SlotCommitGenerationStale));
            auto remaining = budget.maximumReplayBytes;
            for (const auto &entry : archive.Value().Directory().Entries()) {
                // Both opaque stored frames and decoded records must fit the shared restore budget.
                const auto charge = std::max(entry.storedByteLength, entry.decodedByteLength);
                if (charge > remaining)
                    return Backup::Failure(MakeError(SaveErrors::CanonicalCodecLimitExceeded));
                remaining -= charge;
            }
            const auto restored = SaveDeltaSnapshot::Materialize({backup.publication, archive.Value()}, {}, backup.publication, budget);
            if (restored.state.HasError())
                return Backup::Failure(restored.state.ErrorValue());
            if (!expectedHead.empty() && !std::ranges::equal(restored.state.Value().Bytes(), expectedHead))
                return Backup::Failure(MakeError(SaveErrors::CanonicalStateHashMismatch));
            budget.maximumReplayBytes = remaining;
            return Backup::Success(std::move(backup));
        }
    }  // namespace

    /** @copydoc SaveDeltaConsolidation::Prepare */
    Result<SaveDeltaConsolidation> SaveDeltaConsolidation::Prepare(SaveDeltaSource base, std::span<const SaveDeltaSnapshot> chain,
                                                                   SaveDeltaRepositoryView view, std::span<const SaveDeltaReplica> replicas,
                                                                   const SaveDeltaMaintenancePolicy &policy) {
        using Plan = Result<SaveDeltaConsolidation>;
        try {
            const auto selected = SelectReplicas(base, chain, view, replicas, policy);
            if (selected.HasError())
                return Plan::Failure(selected.ErrorValue());
            const auto materialized = SaveDeltaSnapshot::Materialize(base, chain, view.active, policy.replay);
            if (materialized.state.HasError())
                return Plan::Failure(materialized.state.ErrorValue());
            SaveDeltaConsolidation plan;
            plan.holds_.assign(view.holds.begin(), view.holds.end());
            auto budget = policy.replay;
            auto expected = materialized.state.Value().Bytes();
            for (const auto &copy : selected.Value()) {
                auto backup = Drill(copy, policy.signature, budget, expected);
                if (backup.HasError())
                    return Plan::Failure(backup.ErrorValue());
                plan.backups_.push_back(std::move(backup).Value());
                expected = {};
            }

            // A legal or branch hold protects its original replay dependencies, even after a successful drill.
            for (auto edge = chain.rbegin(); edge != chain.rend(); ++edge) {
                if (std::ranges::find(plan.holds_, edge->Target().generation) != plan.holds_.end())
                    break;
                const auto generation = edge->Base().generation;
                if (std::ranges::none_of(plan.backups_, [generation](const SaveDeltaBackup &backup) {
                    return backup.publication.generation == generation;
                }))
                    plan.retirements_.push_back(generation);
            }
            return Plan::Success(std::move(plan));
        } catch (const std::bad_alloc &) {
            return Plan::Failure(MakeError(SaveErrors::ArchiveAllocationFailed));
        }
    }

    /** @copydoc SaveDeltaConsolidation::Retirements */
    Result<std::span<const SlotGenerationId>> SaveDeltaConsolidation::Retirements(SaveDeltaRepositoryView current) const & {
        using Retired = Result<std::span<const SlotGenerationId>>;
        if (backups_.empty() || backups_.front().publication != current.active || current.holds.size() != holds_.size() ||
            !std::ranges::is_permutation(holds_, current.holds))
            return Retired::Failure(MakeError(SaveErrors::SlotCommitGenerationStale));
        return Retired::Success(retirements_);
    }
}  // namespace Horo::Runtime
