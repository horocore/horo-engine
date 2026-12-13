#include "Horo/Runtime/Save/SaveArchiveContainerWriter.h"
#include "Horo/Runtime/Save/SaveCloudRevisionMetadata.h"
#include "Horo/Runtime/Save/SaveErrors.h"
#include "Horo/Runtime/Save/SaveGameplayCheckpoint.h"
#include "Horo/Runtime/Save/SaveManagerProjection.h"
#include "Horo/Runtime/Save/SaveMigration.h"
#include "Horo/Runtime/Save/SaveTestCompositions.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
    using namespace Horo;
    using namespace Horo::Runtime;

    /** @brief The standalone sample stops at a failed prerequisite and prints only its stable code. */
    template <typename T> T Require(Result<T> result) {
        if (result.HasError())
            throw std::runtime_error(result.ErrorValue().code.Value());
        return std::move(result).Value();
    }

    /** @brief Fixed fixture identities. A product supplies persisted IDs and issues fresh generations. */
    template <typename T> T SampleId(std::uint8_t number) {
        std::array<std::uint8_t, 16> id{};
        id.back() = number;
        return Require(T::FromBytes(id));
    }

    struct Player final {
        std::uint8_t hearts{3};
        std::uint8_t shield{};
    };

    /** @brief Schema 1 encodes only the heart count. Never serialize the in-memory C++ layout. */
    class PlayerCapture final : public ICanonicalStateAdapter {
    public:
        explicit PlayerCapture(Player player) : player_(player) {}

        Result<CanonicalCaptureDisposition> Capture(const CanonicalCaptureContext &, ICanonicalCaptureSink &sink) const override {
            const std::array bytes{std::byte{player_.hearts}};
            const auto stored = sink.WriteCopied(SampleId<SaveRecordId>(1), bytes);
            if (stored.HasError())
                return Result<CanonicalCaptureDisposition>::Failure(stored.ErrorValue());
            return Result<CanonicalCaptureDisposition>::Success(CanonicalCaptureDisposition::Captured);
        }

    private:
        Player player_;
    };

    /** @brief Acquire one coherent cut while the game owns the safe point. */
    GameplayCheckpoint CaptureCheckpoint(Player player) {
        const auto owner = Require(SaveParticipantId::Parse("sample.player"));
        const auto schema = Require(ParticipantSchemaVersion::Create(1));
        const auto record = SampleId<SaveRecordId>(1);
        CanonicalStateParticipantRegistry registry;
        Require(registry.Register({.participant = owner,
                                   .schemaVersion = schema,
                                   .scope = SaveParticipantScope::RuntimeScene,
                                   .roles = SaveParticipantRole::Capture | SaveParticipantRole::Restore,
                                   .required = true,
                                   .limits = {.maximumPayloadBytes = 2, .maximumRecordCount = 1, .maximumNestingDepth = 1},
                                   .ownedRecords = {record}},
                                  std::make_shared<PlayerCapture>(player)));
        const auto participants = Require(registry.Snapshot());
        const std::array level{std::byte{1}};
        GameplayCheckpointMetadata metadata{.checkpoint = SampleId<SaveCheckpointId>(1),
                                            .baseline = {SampleId<SaveProjectId>(1),
                                                         SampleId<SaveWorldId>(2),
                                                         SampleId<SaveBaseSceneId>(3),
                                                         Require(ProductSaveCompatibilityVersion::Create(1)),
                                                         {ComputeSha256(level)}},
                                            .spawnAnchor = SampleId<SaveRecordId>(2),
                                            .restartContext = SampleId<SaveRecordId>(3),
                                            .payload = {owner, record, schema},
                                            .display = {"Lantern bridge"}};
        return Require(GameplayCheckpoint::Capture(std::move(metadata),
                                                   {SampleId<CapturedStateId>(1), {42}, 1, 1, participants.Generation()}, 1, participants));
    }

    /** @brief The sample's one-record schema defines its logical state as exactly one canonical byte. */
    FinalizedSaveArchive Encode(const GameplayCheckpoint &checkpoint, const SaveArchiveHeader &header) {
        const auto &record = checkpoint.Snapshot()->Records().front();
        const auto bytes = record.Segment(0);
        const auto &id = record.Record();
        SaveGameManifest manifest{Require(SaveSchemaVersion::Create(1)),
                                  ComputeCanonicalStateHash(bytes),
                                  {{id.participant, id.schemaVersion, true, {id.record}}}};
        const std::array chunks{PreservedSaveChunk{.entry = {.record = id.record,
                                                             .owner = id.participant,
                                                             .storedByteLength = bytes.size(),
                                                             .decodedByteLength = bytes.size(),
                                                             .decodedHash = ComputeSha256(bytes)},
                                                   .storedBytes = {bytes.begin(), bytes.end()}}};
        return Require(SaveArchiveContainerWriter::Write(header, manifest, chunks, Require(ArchiveFormatVersion::Create(1))));
    }

    /** @brief Drive only the deterministic test scheduler, with a fixed maximum number of ticks. */
    SaveCompositionOperationSnapshot Run(DeterministicMockSaveComposition &storage, SaveCompositionRequest request) {
        const auto id = Require(storage.Submit(request));
        for (unsigned tick = 0; tick < 4; ++tick) {
            if (!storage.AdvanceOne())
                break;
        }
        return storage.Snapshot(id).value();
    }

    /** @brief Use the migration planner to add the new shield field in detached state. */
    Player Upgrade(const ValidatedSaveArchive &archive) {
        const auto owner = Require(SaveParticipantId::Parse("sample.player"));
        const auto oldVersion = Require(ParticipantSchemaVersion::Create(1));
        const auto version = Require(ParticipantSchemaVersion::Create(2));
        const auto format = Require(ArchiveFormatVersion::Create(1));
        const auto schema = Require(SaveSchemaVersion::Create(1));
        const auto product = Require(ProductSaveCompatibilityVersion::Create(1));
        SaveCompatibilityPolicy policy{.archiveVersions = {{format, format}},
                                       .saveSchemaVersions = {{schema, schema}},
                                       .productVersions = {{product, product}},
                                       .participants = {
                                           {.participant = owner,
                                            .versions = {{version, version},
                                                         SaveVersionRange<ParticipantSchemaVersionTag>{oldVersion, oldVersion}}}}};
        if (EvaluateSaveCompatibility(archive.Preamble().archiveFormatVersion, archive.Header(), archive.Manifest(), policy).disposition !=
            SaveCompatibilityDisposition::MigrationRequired)
            throw std::runtime_error("Expected the historical player schema");
        SaveMigrationSource source{format, schema, product, {{owner, oldVersion, true}}};
        const auto retained = RetainVerifiedSaveRecords(archive, policy, source);
        if (retained.HasError() || source.participants.front().records.size() != 1 ||
            source.participants.front().records.front().record != SampleId<SaveRecordId>(1) ||
            ComputeCanonicalStateHash(source.participants.front().records.front().payload) != archive.Manifest().canonicalState)
            throw std::runtime_error("Unverified player record");
        ParticipantMigrationStep step{.id = {"sample.player.add-shield"},
                                      .participant = owner,
                                      .from = oldVersion,
                                      .to = version,
                                      .migrateRecord = [](std::span<const std::byte> bytes, const SaveMigrationRecordContext &) {
            using Output = Result<std::vector<std::byte>>;
            if (bytes.size() != 1 || bytes.front() > std::byte{10})
                return Output::Failure(MakeError(SaveErrors::MigrationCandidateInvalid));
            return Output::Success({bytes.front(), std::byte{0}});
        }};
        const std::array definitions{SaveMigrationDefinition{step}};
        auto registry = Require(SaveMigrationRegistry::Create(definitions));
        const auto plan = Require(Require(registry.Snapshot()).Plan(source, {policy, {}}));
        const auto candidate = Require(SaveMigrationExecutor::Migrate(source, plan));
        const auto &bytes = candidate.participants.front().records.front().payload;
        return {std::to_integer<std::uint8_t>(bytes.at(0)), std::to_integer<std::uint8_t>(bytes.at(1))};
    }

    /** @brief Present only copied listing data and retain a generation-bound command. */
    bool Browse(const SaveNamespaceId &scope, const ValidatedSaveArchive &archive) {
        const auto &header = archive.Header();
        const SaveSlotCatalogEntry entry{.publication = {.slot = header.slot,
                                                         .generation = header.slotGeneration,
                                                         .savedAtUnixMilliseconds = header.capturedAtUnixMilliseconds,
                                                         .baseScene = header.baseScene,
                                                         .productCompatibility = header.productCompatibility,
                                                         .saveSchema = archive.Manifest().saveSchemaVersion,
                                                         .projectBuildId = header.projectBuildId,
                                                         .canonicalState = archive.Manifest().canonicalState,
                                                         .archiveContent = archive.Integrity().archiveContent},
                                         .display = {"Lantern bridge"}};
        const SaveNamespaceBindingSnapshot binding{.active = scope, .state = SaveNamespaceBindingState::Available, .revision = 1};
        const SaveSlotIndex catalog{.revision = 1, .entries = {entry}};
        const std::array profiles{SaveManagerProfileSource{scope, true}};
        const std::array assessments{SaveManagerSlotAssessment{header.slot, header.slotGeneration,
                                                               SaveManagerCompatibility::MigrationAvailable,
                                                               SaveManagerIntegrity::Verified}};
        const auto view = Require(SaveManagerProjection::Create({binding, catalog, 1, profiles, assessments, {}, {}}));
        const auto page = Require(view.Page({.maximumRows = 1}));
        if (page.rows.size() != 1)
            return false;
        const auto command = Require(view.Command(SaveManagerCommandKind::Load, page.rows.front().slot));
        const auto refreshed = Require(SaveManagerProjection::Create({binding, catalog, 2, profiles, assessments, {}, {}}));
        std::cout << page.rows.front().displayName << " (migration available)\n";
        return view.ValidateCommand(command).HasValue() && refreshed.ValidateCommand(command).HasError();
    }

    /** @brief Simulate two verified siblings. Keep both pending a choice, regardless of timestamp. */
    bool Diverged(const ValidatedSaveArchive &local, const ValidatedSaveArchive &remote) {
        const auto head = [](const ValidatedSaveArchive &archive) {
            const auto &h = archive.Header();
            return SaveCloudPublicationHead{h.slot, h.slotGeneration, h.parentGeneration, archive.Integrity().archiveContent,
                                            archive.Manifest().canonicalState};
        };
        return CompareSaveCloudHeads(head(local), head(remote)) == SaveCloudHeadRelation::Diverged;
    }

    bool Play() {
        Player player;
        const auto checkpoint = CaptureCheckpoint(player);
        const auto &level = checkpoint.Metadata().baseline;
        SaveArchiveHeader header{.slot = SampleId<SaveGameSlotId>(1),
                                 .slotGeneration = SampleId<SlotGenerationId>(2),
                                 .parentGeneration = SampleId<SlotGenerationId>(1),
                                 .productCompatibility = level.compatibility,
                                 .product = SampleId<ProductStorageId>(1),
                                 .environment = SampleId<EnvironmentStorageId>(2),
                                 .user = SampleId<LocalUserStorageId>(3),
                                 .profile = SampleId<GameProfileId>(4),
                                 .project = level.project,
                                 .world = level.world,
                                 .baseScene = level.baseScene,
                                 .capturedAtUnixMilliseconds = 100,
                                 .engineVersion = "1.0.0",
                                 .projectBuildId = "demo"};
        const SaveNamespaceId scope{header.product, header.environment, UserProfileOwner{header.user, header.profile}};
        const SaveCompositionAddress address{Require(EncodeSaveNamespaceKey(scope)), header.slot};
        auto storage = Require(CreateDeterministicMockSaveComposition({4, 1, 65536}));
        player.hearts = 1;
        const auto saved = Encode(checkpoint, header);
        const auto stored = Run(*storage, {.address = address, .bytes = {saved.Bytes().begin(), saved.Bytes().end()}, .delaySteps = 1});
        if (stored.commit != SaveCompositionCommitOutcome::Committed)
            return false;
        const auto failed = Run(*storage, {.address = address, .bytes = {std::byte{0}}, .fault = SaveCompositionFault::InjectedFailure});
        if (!failed.error || failed.commit != SaveCompositionCommitOutcome::NotCommitted)
            return false;
        const auto loaded = Run(*storage, {.kind = SaveCompositionOperationKind::Load, .address = address});
        if (loaded.state != SaveCompositionOperationState::Completed || !std::ranges::equal(loaded.bytes, saved.Bytes()))
            return false;
        // A failed load never replaces the live player.
        auto damaged = loaded.bytes;
        damaged.back() ^= std::byte{1};
        if (SaveArchiveReader{}.Read(damaged).HasValue() || player.hearts != 1)
            return false;
        const auto archive = Require(SaveArchiveReader{}.Read(loaded.bytes));
        if (archive.Header() != header || !Browse(scope, archive))
            return false;
        header.slotGeneration = SampleId<SlotGenerationId>(3);
        const auto remote = Encode(CaptureCheckpoint(player), header);
        if (!Diverged(archive, Require(SaveArchiveReader{}.Read(remote.Bytes()))))
            return false;
        player = Upgrade(archive);
        std::cout << "Restored " << static_cast<unsigned>(player.hearts) << " hearts, shield " << static_cast<unsigned>(player.shield)
                  << '\n';
        return player.hearts == 3 && player.shield == 0;
    }
}  // namespace

int main() {
    try {
        return Play() ? 0 : 1;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
