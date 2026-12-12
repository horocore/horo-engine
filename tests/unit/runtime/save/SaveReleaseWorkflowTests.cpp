#include "Horo/Runtime/Save/SaveCloudRevisionMetadata.h"
#include "Horo/Runtime/Save/SaveSceneCanonicalState.h"
#include "Horo/Runtime/Save/SaveSlotRecovery.h"
#include "SaveGameplayPersistenceTestUtils.h"
#include "SaveSlotRetentionTestSupport.h"

#include <algorithm>
#include <array>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace Horo::Runtime {
    namespace {
        using namespace SaveSlotRetentionTest;
        namespace GameplayFixture = Test::GameplayPersistence;

        /** @brief Tiny game fixture. Only an explicitly published restore may change the live checkpoint. */
        class Checkpoint final : public IGameplayPersistenceSource {
            class Prepared final : public IPreparedGameplayPersistenceState {
            public:
                Prepared(std::byte &target, std::byte next) : target_(target), next_(next) {}

                void Publish() noexcept override {
                    target_ = next_;
                }

            private:
                std::byte &target_;
                std::byte next_;
            };

        public:
            std::byte progress{};

            Result<std::vector<std::byte>> CaptureRuntimeState(std::uint64_t) const override {
                return Result<std::vector<std::byte>>::Success({progress});
            }

            Result<std::unique_ptr<IPreparedGameplayPersistenceState>> PrepareRuntimeState(std::span<const std::byte> bytes) override {
                using Receipt = Result<std::unique_ptr<IPreparedGameplayPersistenceState>>;
                if (bytes.size() != 1)
                    return Receipt::Failure(MakeError(SaveErrors::RestoreParticipantInvalid));
                return Receipt::Success(std::make_unique<Prepared>(progress, bytes.front()));
            }
        };

        /** @brief Binds a product checkpoint to a fresh runtime module, independent from filesystem owner lifetime. */
        struct Game final {
            std::shared_ptr<Checkpoint> state = std::make_shared<Checkpoint>();
            GameplayPersistenceDescriptor descriptor = GameplayFixture::Descriptor(GameplayPersistenceOwner::Service);
            std::shared_ptr<GameplayPersistenceAdapter> adapter =
                GameplayPersistenceAdapter::Create(descriptor, state, std::make_shared<int>(1)).Value();

            void Restore(const ValidatedSaveArchive &archive, OperationId id, bool moduleAvailable = true) const {
                const auto before = state->progress;
                REQUIRE(ValidateSaveSceneCanonicalArchive(archive, 1ULL << 20U).HasValue());
                const auto selected = archive.SelectChunk(descriptor.record);
                REQUIRE(selected.HasValue());
                REQUIRE(selected.Value());
                const auto &owners = archive.Manifest().participants;
                const auto saved = std::ranges::find(owners, descriptor.participant.participant, &SaveManifestParticipant::participant);
                REQUIRE(saved != owners.end());
                auto staged = adapter->StageRestore(saved->schemaVersion, descriptor.record, *selected.Value());
                REQUIRE(staged.HasValue());
                std::vector<std::unique_ptr<IStagedRestoreParticipant>> receipts;
                receipts.push_back(std::move(staged).Value());
                CanonicalStateParticipantRegistry registry;
                if (moduleAvailable)
                    REQUIRE(registry.Register(descriptor.participant, adapter).HasValue());
                const auto participants = registry.Snapshot().Value();
                auto operation =
                    CreateSaveOperation({.operation = id, .kind = SaveOperationKind::Load, .maximumCompletionCallbacks = 4}).Value();
                const auto handle = operation.Handle();
                const StagedRestoreContext context{.operation = id,
                                                   .registryGeneration = participants.Generation(),
                                                   .sessionGeneration = 2,
                                                   .sceneIncarnation = 3,
                                                   .maximumParticipants = 1};
                auto transaction = StagedRestoreTransaction::Create(context, std::move(operation), participants, std::move(receipts));
                if (!moduleAvailable) {
                    REQUIRE(transaction.HasError());
                    CHECK(transaction.ErrorValue().code.Value() == SaveErrors::RestoreParticipantInvalid.code.Value());
                    REQUIRE(handle.Snapshot());
                    CHECK(handle.Snapshot()->state == SaveOperationState::Failed);
                    CHECK(state->progress == before);
                    return;
                }
                REQUIRE(transaction.HasValue());
                auto restore = std::move(transaction).Value();
                REQUIRE(restore.Prepare().HasValue());
                CHECK(state->progress == before);
                REQUIRE(restore.Activate({participants.Generation(), 2, 3}).HasValue());
                REQUIRE(handle.Snapshot());
                CHECK(handle.Snapshot()->state == SaveOperationState::Completed);
                CHECK(handle.Snapshot()->commit == SaveOperationCommitOutcome::Committed);
                REQUIRE_FALSE(restore.Trace().empty());
                CHECK(restore.Trace().back().phase == StagedRestorePhase::Activate);
                for (std::size_t i = 0; i < restore.Trace().size(); ++i)
                    CHECK(restore.Trace()[i].sequence == i + 1);
            }
        };

        /** @brief The real product compatibility filter admits only the schema and participants captured below. */
        void Configure(RetentionFixture &fixture, const Game &game) {
            auto &native = fixture.native;
            native.owner.reset();
            const auto one = V<ParticipantSchemaVersion>(1);
            const auto &participant = game.descriptor.participant;
            const auto version = participant.schemaVersion;
            native.policy.compatibility.participants =
                {{.participant = SaveSceneCanonicalLayoutParticipant(), .versions = {.direct = {one, one}}, .required = true},
                 {.participant = participant.participant, .versions = {.direct = {version, version}}, .required = true}};
            native.Open();
        }

        /** @brief One production directory record, including the real decoded digest. */
        PreservedSaveChunk Chunk(SaveRecordId id, const SaveParticipantId &owner, std::span<const std::byte> bytes) {
            return {{id, owner, 0, bytes.size(), bytes.size(), 1, SaveChunkCodec::Raw, ComputeSha256(bytes)}, {bytes.begin(), bytes.end()}};
        }

        /** @brief Captures game state through the registry and independently finalizes a real schema-two archive. */
        SaveStorageWrite Capture(const Game &game, const SaveSlotLifecycleTarget &target, std::uint8_t generation) {
            auto header = ArchiveReaderTest::Header();
            header.slot = target.address.slot;
            header.slotGeneration = Id<SlotGenerationId>(generation);
            header.parentGeneration = target.generation;
            // Deliberately skew display clocks between devices. They cannot choose the winner.
            header.capturedAtUnixMilliseconds -= generation;
            header.playTimeNanoseconds += generation;
            const auto snapshot = GameplayFixture::CaptureRegisteredState(game.adapter);
            REQUIRE(snapshot.Records().size() == 1);
            const auto payload = snapshot.Records().front().Segment(0);
            const auto record = game.descriptor.record;
            const auto &participant = game.descriptor.participant;
            const auto owner = SaveSceneCanonicalLayoutParticipant();
            const auto self = SaveSceneCanonicalLayoutRecord();
            const auto version = V<ParticipantSchemaVersion>(1);
            using enum SaveSceneCanonicalRepresentation;
            const std::array layout{SaveSceneCanonicalLayoutEntry{record, Known}, SaveSceneCanonicalLayoutEntry{self, Known}};
            const auto encoded = EncodeSaveSceneCanonicalLayout(layout);
            REQUIRE(encoded.HasValue());
            const auto bytes = encoded.Value().Bytes();
            const std::array layoutRecords{SaveSceneCanonicalRecord{self, bytes}};
            const std::array gameRecords{SaveSceneCanonicalRecord{record, payload}};
            const std::array participants{SaveSceneCanonicalParticipant{owner, version, layoutRecords},
                                          SaveSceneCanonicalParticipant{participant.participant, participant.schemaVersion, gameRecords}};
            const auto canonical = EncodeSaveSceneCanonicalState(header, participants);
            REQUIRE(canonical.HasValue());
            const SaveGameManifest manifest{V<SaveSchemaVersion>(2),
                                            ComputeCanonicalStateHash(canonical.Value().Bytes()),
                                            {{owner, version, true, {self}},
                                             {participant.participant, participant.schemaVersion, true, {record}}}};
            const std::array chunks{Chunk(record, participant.participant, payload), Chunk(self, owner, bytes)};
            const auto file = SaveArchiveContainerWriter::Write(header, manifest, chunks, V<ArchiveFormatVersion>(2));
            REQUIRE(file.HasValue());
            const auto archive = SaveArchiveReader{}.Read(file.Value().Archive().bytes);
            REQUIRE(archive.HasValue());
            REQUIRE(ValidateSaveSceneCanonicalArchive(archive.Value(), 1ULL << 20U).HasValue());
            SaveSlotCatalogEntry entry{.publication = {.slot = header.slot,
                                                       .generation = header.slotGeneration,
                                                       .kind = SaveSlotKind::Auto,
                                                       .savedAtUnixMilliseconds = header.capturedAtUnixMilliseconds,
                                                       .playTimeNanoseconds = header.playTimeNanoseconds,
                                                       .baseScene = header.baseScene,
                                                       .productCompatibility = header.productCompatibility,
                                                       .saveSchema = manifest.saveSchemaVersion,
                                                       .projectBuildId = header.projectBuildId,
                                                       .canonicalState = manifest.canonicalState,
                                                       .archiveContent = archive.Value().Integrity().archiveContent}};
            return {std::move(entry), file.Value().Archive()};
        }

        /** @brief The same pinned slot survives two pre-publication failures and a lost durability acknowledgement. */
        void InterruptPublication(RetentionFixture &fixture, const SaveStorageWrite &next, const SaveStorageWrite &prior) {
            auto &native = fixture.native;
            const auto target = native.Target(1);
            const auto cloud = fixture.Cloud();
            auto attempt = [&](const CancellationToken &token = {}) {
                return native.owner->CommitSave(target, next, 30, false, token, &cloud);
            };
            CancellationSource cancel;
            native.fault.action = [&](auto stage, auto kind) {
                if (stage == SaveSlotLifecycleIoStage::DirectorySync && kind == SaveSlotLifecycleFileKind::Generation)
                    cancel.RequestCancellation();
            };
            const auto cancelled = attempt(cancel.Token());
            native.fault.action = {};
            REQUIRE(cancelled.HasError());
            CHECK(cancelled.ErrorValue().code.Value() == SaveErrors::OperationCancelled.code.Value());
            native.Reopen();
            REQUIRE(native.owner->Reconcile(native.Access()).HasValue());
            CHECK(native.ExportBytes(1) == *prior.archive.bytes);

            native.InjectFailure(SaveSlotLifecycleIoStage::Write, SaveSlotLifecycleFileKind::Generation);
            const auto full = attempt();
            REQUIRE(full.HasError());
            CHECK(full.ErrorValue().code.Value() == SaveErrors::StorageDiskFull.code.Value());
            native.Reopen();
            REQUIRE(native.owner->Reconcile(native.Access()).HasValue());
            CHECK(native.ExportBytes(1) == *prior.archive.bytes);
            CHECK(native.Index().revision == target.catalogRevision);

            native.InjectFailure(SaveSlotLifecycleIoStage::DirectorySync, SaveSlotLifecycleFileKind::Catalog);
            const auto unknown = attempt();
            REQUIRE(unknown.HasError());
            REQUIRE(unknown.ErrorValue().code.Value() == SaveErrors::SlotCommitOutcomeUnknown.code.Value());
            native.Reopen();
            REQUIRE(native.owner->Reconcile(native.Access()).HasValue());
            REQUIRE(native.owner->Reconcile(native.Access()).HasValue());
            CHECK(native.ExportBytes(1) == *next.archive.bytes);
            CHECK(native.Target(1).generation == next.metadata.publication.generation);
            CHECK(native.Index().revision == target.catalogRevision + 1);
            CHECK_FALSE(std::filesystem::exists(native.Slots() / ".lifecycle.journal"));
        }

        /** @brief Compares two real descendants through local cloud admission, without selecting a winner by time. */
        void InspectFork(RetentionFixture &fixture, const SaveStorageWrite &remote, const SaveStorageWrite &local) {
            auto &native = fixture.native;
            const auto pair = native.owner->ReadCloudRevision(native.Access(), fixture.CloudScope());
            REQUIRE(pair.HasValue());
            const auto target = native.Target(1);
            ++native.host.binding.revision;
            const auto stale = native.owner->InspectCloudDownload(target, pair.Value(), remote.archive);
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == SaveErrors::NamespaceStale.code.Value());
            CHECK(native.host.leases == 0);
            const auto conflict = native.owner->InspectCloudDownload(native.Target(1), pair.Value(), remote.archive);
            REQUIRE(conflict.HasValue());
            CHECK(conflict.Value().relation == SaveCloudHeadRelation::Diverged);
            CHECK_FALSE(conflict.Value().equivalentGameplay);
            CHECK(conflict.Value().localGeneration == local.metadata.publication.generation);
            CHECK(conflict.Value().remoteGeneration == remote.metadata.publication.generation);
            CHECK(conflict.Value().catalogRevision == native.Index().revision);
            CHECK(conflict.Value().local.savedAtUnixMilliseconds == local.metadata.publication.savedAtUnixMilliseconds);
            CHECK(conflict.Value().remote.savedAtUnixMilliseconds == remote.metadata.publication.savedAtUnixMilliseconds);
            CHECK(conflict.Value().local.playTimeNanoseconds == local.metadata.publication.playTimeNanoseconds);
            CHECK(conflict.Value().remote.playTimeNanoseconds == remote.metadata.publication.playTimeNanoseconds);
            const SaveCloudObjectRef object{{std::byte{1}, std::byte{2}}, std::vector{std::byte{9}}};
            const auto overwrite = native.owner->ApplyCloudDescendant(native.Target(1), pair.Value(), object, remote.archive);
            REQUIRE(overwrite.HasError());
            CHECK(overwrite.ErrorValue().code.Value() == SaveErrors::SlotCommitGenerationStale.code.Value());
            CHECK(native.Index().revision == conflict.Value().catalogRevision);
            CHECK(native.ExportBytes(1) == *local.archive.bytes);
        }

        /** @brief Corruption preserves the running game. Only the pre-existing retained copy can recover it. */
        void Recover(RetentionFixture &fixture, const Game &game, const SaveStorageWrite &local, const SaveStorageWrite &prior) {
            auto &native = fixture.native;
            const auto snapshot = fixture.Snapshot();
            REQUIRE(snapshot.retained.size() == 1);
            const auto &retained = snapshot.retained.front();
            REQUIRE(retained.backup);
            REQUIRE(retained.entry == prior.metadata);
            const auto path = native.Generation(local.metadata.publication.generation);
            auto damaged = DiskBytes(path);
            damaged.at(SaveArchivePreambleByteLength) ^= std::byte{1};
            WriteBytes(path, damaged);
            native.Reopen();
            const auto rejected = native.owner->Execute(native.Export(1));
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == SaveErrors::ArchiveContentHashMismatch.code.Value());
            CHECK(game.state->progress == std::byte{42});

            // Read after restart and rejection. An in-memory pre-fault copy cannot qualify the backup.
            const auto backup = native.owner->ReadBackup(fixture.RetainedTarget(retained));
            REQUIRE(backup.HasValue());
            REQUIRE(*backup.Value().bytes == *prior.archive.bytes);
            const auto disk = std::make_shared<const std::vector<std::byte>>(DiskBytes(path));
            const SaveSlotRecoveryArtifact current{local.metadata, {disk}, 3};
            const std::array backups{SaveSlotRecoveryArtifact{retained.entry, backup.Value(), 1}};
            const SaveArchiveRecoveryValidator validator{SaveArchiveReader{}, native.policy.compatibility};
            const auto plan = SaveSlotRecoveryPlanner(validator, {})
                                  .Build({.slot = local.metadata.publication.slot,
                                          .trigger = SaveSlotRecoveryTrigger::CorruptCurrent,
                                          .current = current,
                                          .backups = backups});
            REQUIRE(plan.HasValue());
            REQUIRE(plan.Value().promotion);
            CHECK(plan.Value().decision == SaveSlotRecoveryDecision::AutomaticPromotion);
            CHECK(plan.Value().retainedQuarantine.size() == 1);
            const auto &selected = plan.Value().promotion->artifact;
            REQUIRE(selected.metadata == prior.metadata);
            game.Restore(ReadOwned(*selected.archive.bytes), 3);
            CHECK(game.state->progress == std::byte{10});
            CHECK(DiskBytes(path) == damaged);
            CHECK(native.host.leases == 0);
        }

        TEST_CASE("Save release workflow preserves gameplay and both fork heads through interrupted rotation and recovery",
                  "[runtime][save][release-workflow][qualification][headless]") {
            RetentionFixture fixture;
            auto &native = fixture.native;
            Game first;
            Configure(fixture, first);
            first.state->progress = std::byte{10};
            const auto initial = Capture(first, native.Target(1), 10);
            REQUIRE(native.owner->CommitSave(native.Target(1), initial, 10).HasValue());
            // Rotation protects the newest autosave. Advance the ring before replacing slot one.
            first.state->progress = std::byte{20};
            const auto sibling = Capture(first, native.Target(2), 20);
            REQUIRE(native.owner->CommitSave(native.Target(2), sibling, 20).HasValue());

            const auto parent = native.Target(1);
            first.state->progress = std::byte{42};
            const auto local = Capture(first, parent, 30);
            Game otherDevice;
            otherDevice.state->progress = std::byte{77};
            const auto remote = Capture(otherDevice, parent, 31);
            InterruptPublication(fixture, local, initial);
            Game restarted;
            const auto admitted = ReadOwned(native.ExportBytes(1));
            restarted.state->progress = std::byte{99};
            restarted.Restore(admitted, 1, false);
            CHECK(restarted.state->progress == std::byte{99});
            restarted.Restore(admitted, 2);
            CHECK(restarted.state->progress == std::byte{42});
            InspectFork(fixture, remote, local);
            Recover(fixture, restarted, local, initial);
            CHECK(native.ExportBytes(2) == *sibling.archive.bytes);
            Game remoteRestart;
            remoteRestart.Restore(ReadOwned(*remote.archive.bytes), 4);
            CHECK(remoteRestart.state->progress == std::byte{77});
        }
    }  // namespace
}  // namespace Horo::Runtime
