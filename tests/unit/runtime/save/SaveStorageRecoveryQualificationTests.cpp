#include "Horo/Runtime/Save/SaveSceneCanonicalState.h"
#include "Horo/Runtime/Save/SaveSlotIndex.h"
#include "Horo/Runtime/Save/SaveSlotRecovery.h"
#include "Horo/Runtime/Save/SaveTestCompositions.h"
#include "SaveArchiveReaderTestHelpers.h"
#include "SaveFilesystemTestSupport.h"
#include "SaveSlotLifecycleTestSupport.h"

#include <array>
#include <memory>
#include <optional>
#include <utility>

namespace Horo::Runtime {
    namespace {
        using namespace ArchiveReaderTest;
        using namespace SaveFilesystemTest;

        /** @brief Derives exact catalog evidence from production reader admission, never fabricated digests. */
        SaveSlotCatalogEntry Catalog(const ValidatedSaveArchive &archive) {
            const auto &header = archive.Header();
            return {.publication = {.slot = header.slot,
                                    .generation = header.slotGeneration,
                                    .savedAtUnixMilliseconds = header.capturedAtUnixMilliseconds,
                                    .playTimeNanoseconds = header.playTimeNanoseconds,
                                    .baseScene = header.baseScene,
                                    .productCompatibility = header.productCompatibility,
                                    .saveSchema = archive.Manifest().saveSchemaVersion,
                                    .projectBuildId = header.projectBuildId,
                                    .canonicalState = archive.Manifest().canonicalState,
                                    .archiveContent = archive.Integrity().archiveContent},
                    .display = {.displayName = "Duplicate display label"}};
        }

        /** @brief Reopens physical storage for the exact admitted archive namespace. */
        SaveFilesystemStorage OpenArchiveStorage(const ProductSaveRoot &root, const SaveArchiveHeader &header) {
            const SaveNamespaceId name{header.product, header.environment, UserProfileOwner{header.user, header.profile}};
            auto opened = SaveFilesystemStorage::Open(root, name);
            REQUIRE(opened.HasValue());
            return std::move(opened).Value();
        }

        /** @brief Bounds physical bytes before production validation and keeps the source evidence immutable. */
        ImmutableSaveArchive ReadArchive(const SaveFilesystemStorage &storage, const SaveGameSlotId slot, const std::size_t maximumBytes) {
            auto bytes = storage.Read(slot, maximumBytes);
            REQUIRE(bytes.HasValue());
            return {std::make_shared<const std::vector<std::byte>>(std::move(bytes).Value())};
        }

        /** @brief Admits independent fixture bytes before deriving filesystem ownership. */
        ValidatedSaveArchive AdmitFixture(const std::vector<std::byte> &bytes) {
            auto admitted = SaveArchiveReader{}.Read(bytes);
            REQUIRE(admitted.HasValue());
            return std::move(admitted).Value();
        }

        /** @brief Owns one physically published valid archive and all of its root/storage lifetimes. */
        struct NativeArchiveFixture final {
            TemporaryDirectory temporary;
            FixedEnvironment environment;
            const std::vector<std::byte> bytes = MakeArchive().bytes;
            const ValidatedSaveArchive admitted = AdmitFixture(bytes);
            const ProductSaveRoot root =
                Resolve({.product = admitted.Header().product, .platform = SaveRootPlatform::Test, .testStateRoot = temporary.Path()},
                        environment);
            SaveFilesystemStorage storage = OpenArchiveStorage(root, admitted.Header());

            NativeArchiveFixture() {
                REQUIRE(storage.Replace(admitted.Header().slot, bytes).HasValue());
            }
        };

        TEST_CASE("Corrupt native current archives yield verified LKG plans without overwriting either evidence",
                  "[save][qualification][filesystem][recovery]") {
            NativeArchiveFixture fixture;
            const auto &header = fixture.admitted.Header();
            auto &storage = fixture.storage;
            const SaveSlotRecoveryArtifact backup{Catalog(fixture.admitted), ReadArchive(storage, header.slot, fixture.bytes.size()), 1};
            auto corruptBytes = fixture.bytes;
            corruptBytes[SaveArchivePreambleByteLength] ^= std::byte{1};
            REQUIRE(storage.Replace(header.slot, corruptBytes).HasValue());
            const SaveSlotRecoveryArtifact current{Catalog(fixture.admitted), ReadArchive(storage, header.slot, fixture.bytes.size()), 2};
            SaveArchiveRecoveryValidator validator{SaveArchiveReader{}, UnknownPolicy()};
            const std::array backups{backup};
            const auto planned =
                SaveSlotRecoveryPlanner(validator, {})
                    .Build(
                        {.slot = header.slot, .trigger = SaveSlotRecoveryTrigger::CorruptCurrent, .current = current, .backups = backups});
            REQUIRE(planned.HasValue());
            REQUIRE(planned.Value().promotion);
            CHECK(planned.Value().promotion->artifact.archive.bytes == backup.archive.bytes);
            CHECK(planned.Value().decision == SaveSlotRecoveryDecision::AutomaticPromotion);
            CHECK(planned.Value().currentValidation->state == SaveSlotRecoveryValidationState::Corrupt);
            CHECK(storage.Read(header.slot, fixture.bytes.size()).Value() == corruptBytes);
            CHECK(*backup.archive.bytes == fixture.bytes);
            CHECK(planned.Value().retainedQuarantine.size() == 1);
        }

        TEST_CASE("Native archive compatibility failures retain distinct evidence and require recovery confirmation",
                  "[save][qualification][filesystem][recovery]") {
            NativeArchiveFixture fixture;
            const auto &header = fixture.admitted.Header();
            auto &storage = fixture.storage;
            const auto archive = ReadArchive(storage, header.slot, fixture.bytes.size());
            auto wrongScope = Catalog(fixture.admitted);
            wrongScope.publication.slot = Test::Id<SaveGameSlotId>(9);
            const SaveSlotRecoveryArtifact current{wrongScope, archive, 2};
            const std::array backups{SaveSlotRecoveryArtifact{Catalog(fixture.admitted), archive, 1}};
            SaveArchiveRecoveryValidator validator{SaveArchiveReader{}, UnknownPolicy()};
            const auto planned = SaveSlotRecoveryPlanner(validator, {})
                                     .Build({.slot = header.slot,
                                             .trigger = SaveSlotRecoveryTrigger::IncompatibleCurrent,
                                             .current = current,
                                             .backups = backups});
            REQUIRE(planned.HasValue());
            CHECK(planned.Value().RequiresUserConfirmation());
            CHECK(planned.Value().currentValidation->state == SaveSlotRecoveryValidationState::Incompatible);
            CHECK(storage.Read(header.slot, fixture.bytes.size()).Value() == fixture.bytes);
        }

        TEST_CASE("Startup excludes internally corrupt backups even when the envelope and trusted catalog agree",
                  "[save][qualification][recovery]") {
            const auto compressed = GENERATE(false, true);
            auto damaged = compressed ? MakeCompressedArchive(std::vector<std::byte>(512, std::byte{1})) : MakeArchive();
            // The archive was finalized with a wrong decoded digest. Outer integrity alone still passes.
            damaged.bytes[damaged.chunkEntryOffset + 156] ^= std::byte{1};
            Rehash(damaged);
            const auto invalid = AdmitFixture(damaged.bytes);
            const auto original = MakeArchive();
            const auto valid = AdmitFixture(original.bytes);
            const auto slot = valid.Header().slot;
            const std::array
                backups{SaveSlotRecoveryArtifact{Catalog(invalid), {std::make_shared<const std::vector<std::byte>>(damaged.bytes)}, 2},
                        SaveSlotRecoveryArtifact{Catalog(valid), {std::make_shared<const std::vector<std::byte>>(original.bytes)}, 1}};
            auto policy = UnknownPolicy();
            policy.archiveVersions.direct.maximum = V<ArchiveFormatVersion>(2);
            const SaveArchiveRecoveryValidator validator{SaveArchiveReader{}, policy};
            const SaveSlotRecoveryPlanner planner{validator, {.automaticPromotion = SaveSlotRecoveryAutomaticPolicy::CorruptOrInterrupted}};
            for (int startup = 0; startup < 2; ++startup) {
                const auto plan =
                    planner.Build({.slot = slot, .trigger = SaveSlotRecoveryTrigger::InterruptedPublication, .backups = backups});
                REQUIRE(plan.HasValue());
                REQUIRE(plan.Value().promotion);
                CHECK(plan.Value().promotion->artifact.archive.bytes == backups.back().archive.bytes);
                REQUIRE(plan.Value().quarantine.size() == 1);
                const auto &validation = plan.Value().quarantine.front().validation;
                CHECK(validation.state == SaveSlotRecoveryValidationState::Corrupt);
                REQUIRE(validation.diagnostic);
                CHECK(validation.diagnostic->code.Value() == SaveErrors::ArchiveChunkHashMismatch.code.Value());
                CHECK(plan.Value().cleanup.empty());
            }
        }

        TEST_CASE("Schema two recovery verifies the canonical aggregate independently of chunk and archive integrity",
                  "[save][qualification][recovery]") {
            const bool wrongState = GENERATE(false, true);
            const auto header = Header();
            const auto owner = SaveSceneCanonicalLayoutParticipant();
            const auto self = SaveSceneCanonicalLayoutRecord();
            const auto version = V<ParticipantSchemaVersion>(1);
            const std::array layout{SaveSceneCanonicalLayoutEntry{self, SaveSceneCanonicalRepresentation::Known}};
            const auto encoded = EncodeSaveSceneCanonicalLayout(layout);
            REQUIRE(encoded.HasValue());
            const auto bytes = encoded.Value().Bytes();
            const std::array records{SaveSceneCanonicalRecord{self, bytes}};
            const std::array participants{SaveSceneCanonicalParticipant{owner, version, records}};
            const auto canonical = EncodeSaveSceneCanonicalState(header, participants);
            REQUIRE(canonical.HasValue());
            auto hash = ComputeCanonicalStateHash(canonical.Value().Bytes());
            if (wrongState)
                hash.value.bytes.front() ^= 1;
            const SaveGameManifest manifest{V<SaveSchemaVersion>(2), hash, {{owner, version, true, {self}}}};
            const std::array chunks{
                PreservedSaveChunk{{self, owner, 0, bytes.size(), bytes.size(), 1, SaveChunkCodec::Raw, ComputeSha256(bytes)},
                                   {bytes.begin(), bytes.end()}}};
            const auto file = SaveArchiveContainerWriter::Write(header, manifest, chunks, V<ArchiveFormatVersion>(1));
            REQUIRE(file.HasValue());
            const auto admitted = SaveArchiveReader{}.Read(file.Value().Archive().bytes);
            REQUIRE(admitted.HasValue());
            auto policy = UnknownPolicy();
            policy.saveSchemaVersions.direct.maximum = manifest.saveSchemaVersion;
            policy.participants.front().participant = owner;
            const SaveArchiveRecoveryValidator validator{SaveArchiveReader{}, policy};
            const auto result = validator.Validate({Catalog(admitted.Value()), file.Value().Archive(), 1}, header.slot);
            REQUIRE(result.HasValue());
            CHECK(result.Value().state == (wrongState ? SaveSlotRecoveryValidationState::Corrupt : SaveSlotRecoveryValidationState::Valid));
        }

        TEST_CASE("A trusted reader budget cannot label a complete current archive corrupt", "[save][qualification][recovery]") {
            const auto original = MakeArchive();
            const auto valid = AdmitFixture(original.bytes);
            const SaveSlotRecoveryArtifact current{Catalog(valid), {std::make_shared<const std::vector<std::byte>>(original.bytes)}, 1};
            SaveArchiveReaderLimits limits;
            limits.maximumReadWorkBytes = original.bytes.size() * 3;
            const SaveArchiveRecoveryValidator validator{SaveArchiveReader{limits}, UnknownPolicy()};
            const auto result = validator.Validate(current, valid.Header().slot);
            REQUIRE(result.HasValue());
            CHECK(result.Value().state == SaveSlotRecoveryValidationState::Incompatible);
            REQUIRE(result.Value().diagnostic);
            CHECK(result.Value().diagnostic->code.Value() == SaveErrors::ArchiveFramingLimitExceeded.code.Value());
        }

        TEST_CASE("Explicit startup reconciliation verifies lone selected bytes before reporting a clean catalog",
                  "[save][qualification][filesystem][recovery]") {
            const auto wrongGeneration = GENERATE(false, true);
            SaveSlotLifecycleTest::Fixture fixture;
            const auto selected = fixture.Import(10);
            const auto generation = fixture.Generation(selected.entry->publication.generation);
            const auto original = fixture.ExportBytes(10);
            const auto catalogPath = fixture.Slots() / ".lifecycle.catalog";
            const auto catalog = SaveSlotLifecycleTest::DiskBytes(catalogPath);
            auto damaged = original;
            if (wrongGeneration) {
                const auto verified = SaveSlotLifecycleTest::ReadOwned(original);
                auto header = verified.Header();
                header.slotGeneration = Id<SlotGenerationId>(90);
                damaged = SaveSlotLifecycleTest::RewriteHeader(verified, header);
            } else {
                damaged.resize(damaged.size() / 2);
            }
            SaveSlotLifecycleTest::WriteBytes(generation, damaged);
            for (int startup = 0; startup < 2; ++startup) {
                fixture.Reopen();
                const auto result = fixture.owner->Reconcile(fixture.Access());
                CHECK(result.HasError());
                CHECK(fixture.host.leases == 0);
                CHECK(SaveSlotLifecycleTest::DiskBytes(catalogPath) == catalog);
                CHECK(SaveSlotLifecycleTest::DiskBytes(generation) == damaged);
            }
            SaveSlotLifecycleTest::WriteBytes(generation, original);
            fixture.Reopen();
            const auto restored = fixture.owner->Reconcile(fixture.Access());
            REQUIRE(restored.HasValue());
            CHECK_FALSE(restored.Value());
            CHECK(fixture.ExportBytes(10) == original);
        }

        TEST_CASE("Index reconstruction from native verified archives excludes staging and preserves authoritative bytes",
                  "[save][qualification][filesystem][index]") {
            NativeArchiveFixture fixture;
            const auto &header = fixture.admitted.Header();
            auto &storage = fixture.storage;
            const auto bytes = ReadArchive(storage, header.slot, fixture.bytes.size());
            const auto verified = SaveArchiveReader{}.Read(bytes.bytes);
            REQUIRE(verified.HasValue());
            const auto entry = Catalog(verified.Value());
            const std::array observations{SaveSlotArtifactObservation{SaveSlotArtifactState::Temporary, std::nullopt, header.slot},
                                          SaveSlotArtifactObservation{SaveSlotArtifactState::Committed, entry, std::nullopt}};
            auto created = SaveSlotIndexRebuilder::Create(std::nullopt, 1);
            REQUIRE(created.HasValue());
            auto rebuilder = std::move(created).Value();
            REQUIRE(rebuilder.Consume(observations, 1).Value() == 1);
            REQUIRE(rebuilder.Consume(std::span{observations}.subspan(1), 1).Value() == 1);
            const auto rebuilt = rebuilder.Finalize();
            REQUIRE(rebuilt.HasValue());
            REQUIRE(rebuilt.Value().candidate.entries.size() == 1);
            CHECK(rebuilt.Value().candidate.entries.front() == entry);
            CHECK(ValidateSaveSlotIndex(rebuilt.Value().candidate).HasValue());
            CHECK(storage.Read(header.slot, fixture.bytes.size()).Value() == fixture.bytes);
        }

        TEST_CASE("Deterministic archive publication faults preserve the same admitted source bytes",
                  "[save][qualification][deterministic][headless]") {
            const auto fixture = MakeArchive();
            auto admitted = SaveArchiveReader{}.Read(fixture.bytes);
            REQUIRE(admitted.HasValue());
            const auto &header = admitted.Value().Header();
            const SaveNamespaceId name{header.product, header.environment, UserProfileOwner{header.user, header.profile}};
            const SaveCompositionAddress address{EncodeSaveNamespaceKey(name).Value(), header.slot};
            auto created = CreateDeterministicMockSaveComposition({4, 1, fixture.bytes.size()});
            REQUIRE(created.HasValue());
            auto composition = std::move(created).Value();
            REQUIRE(composition->Submit({.address = address, .bytes = fixture.bytes}).HasValue());
            REQUIRE(composition->AdvanceOne());
            auto damaged = fixture.bytes;
            damaged.back() ^= std::byte{1};
            auto attempt = composition->Submit({.address = address, .bytes = damaged, .fault = SaveCompositionFault::InjectedFailure});
            REQUIRE(attempt.HasValue());
            REQUIRE(composition->AdvanceOne());
            const auto failed = composition->Snapshot(attempt.Value());
            REQUIRE(failed);
            CHECK(failed->state == SaveCompositionOperationState::Failed);
            CHECK(failed->commit == SaveCompositionCommitOutcome::NotCommitted);
            const auto retained = composition->ObjectSnapshot(address);
            REQUIRE(retained);
            CHECK(*retained == fixture.bytes);
            CHECK(SaveArchiveReader{}.Read(*retained).HasValue());
        }
    }  // namespace
}  // namespace Horo::Runtime
