#include "Horo/Runtime/Save/SaveArchiveContainerWriter.h"
#include "Horo/Runtime/Save/SaveDeltaSnapshot.h"
#include "SaveCatalogTestUtils.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <utility>

using namespace Horo;
using namespace Horo::Runtime;
using namespace Horo::Runtime::Test;

namespace {
    /** @brief Full independent scene writer input. Small IDs sort before the reserved layout record. */
    struct Fixture final {
        std::uint8_t generation{1};
        std::uint8_t parent{};
        std::uint8_t profile{6};
        std::uint32_t schema{1};
        std::uint64_t time{1};
        std::vector<std::pair<std::uint8_t, std::uint8_t>> values{{1, 10}, {2, 20}};
        bool corruptHash{};
        bool compress{};
        bool opaque{};
    };

    /** @brief Pinned immutable reader storage, independent catalog facts and the golden full logical stream. */
    struct Full final {
        SaveSlotPublicationMetadata publication;
        ValidatedSaveArchive archive;
        CanonicalEncodedValue canonical;
        std::shared_ptr<const std::vector<std::byte>> bytes;

        [[nodiscard]] SaveDeltaReplica Replica() const {
            return {publication.generation, *bytes};
        }

        [[nodiscard]] SaveDeltaSource Source() const {
            return {publication, archive};
        }
    };

    /** @brief Builds the real required layout and independently finalizes each archive before deriving any deltas. */
    Full MakeFull(const Fixture &fixture) {
        SaveArchiveHeader header{.slot = Id<SaveGameSlotId>(1),
                                 .slotGeneration = Id<SlotGenerationId>(fixture.generation),
                                 .parentGeneration = std::nullopt,
                                 .productCompatibility = V<ProductSaveCompatibilityVersion>(1),
                                 .product = Id<ProductStorageId>(3),
                                 .environment = Id<EnvironmentStorageId>(4),
                                 .user = Id<LocalUserStorageId>(5),
                                 .profile = Id<GameProfileId>(fixture.profile),
                                 .project = Id<SaveProjectId>(7),
                                 .world = Id<SaveWorldId>(8),
                                 .baseScene = Id<SaveBaseSceneId>(9),
                                 .capturedAtUnixMilliseconds = fixture.time,
                                 .engineVersion = "fixture",
                                 .projectBuildId = "fixture"};
        if (fixture.parent != 0)
            header.parentGeneration = Id<SlotGenerationId>(fixture.parent);
        const auto owner = SaveParticipantId::Parse("project.state").Value();
        const auto schema = V<ParticipantSchemaVersion>(fixture.schema);
        const auto layout = SaveSceneCanonicalLayoutParticipant();
        const auto self = SaveSceneCanonicalLayoutRecord();
        const auto version = V<ParticipantSchemaVersion>(1);
        std::vector<SaveSceneCanonicalLayoutEntry> tags;
        std::vector<SaveRecordId> ids;
        std::vector<SaveSceneCanonicalRecord> records;
        std::vector<std::vector<std::byte>> payloads;
        std::vector<PreservedSaveChunk> chunks;
        using enum SaveSceneCanonicalRepresentation;
        for (const auto &[id, value] : fixture.values) {
            const auto record = Id<SaveRecordId>(id);
            tags.push_back({record, fixture.opaque ? Opaque : Known});
            ids.push_back(record);
            const auto &bytes = payloads.emplace_back(64, static_cast<std::byte>(value));
            const auto encoded = EncodeSaveChunk(bytes,
                                                 {.preferred = fixture.compress ? SaveChunkCodec::Deflate : SaveChunkCodec::Raw,
                                                  .minimumByteLength = 1,
                                                  .required = fixture.compress},
                                                 {});
            REQUIRE(encoded.HasValue());
            const auto &chunk = encoded.Value();
            chunks.push_back({{record, owner, 0, chunk.stored.size(), bytes.size(), 1, chunk.codec, chunk.decodedHash}, chunk.stored});
            if (fixture.opaque)
                records.push_back({record, SaveSceneCanonicalOpaque{chunk.codec, chunk.stored.size(), bytes.size(), 1, chunk.decodedHash,
                                                                    chunks.back().storedBytes}});
            else
                records.push_back({record, std::span<const std::byte>{bytes}});
        }
        tags.push_back({self, Known});
        const auto encoded = EncodeSaveSceneCanonicalLayout(tags);
        REQUIRE(encoded.HasValue());
        const auto bytes = encoded.Value().Bytes();
        chunks.push_back(
            {{self, layout, 0, bytes.size(), bytes.size(), 1, SaveChunkCodec::Raw, ComputeSha256(bytes)}, {bytes.begin(), bytes.end()}});
        const std::array layoutRecords{SaveSceneCanonicalRecord{self, bytes}};
        const std::array owners{SaveSceneCanonicalParticipant{layout, version, layoutRecords},
                                SaveSceneCanonicalParticipant{owner, schema, records}};
        auto canonical = EncodeSaveSceneCanonicalState(header, owners);
        REQUIRE(canonical.HasValue());
        auto hash = ComputeCanonicalStateHash(canonical.Value().Bytes());
        if (fixture.corruptHash)
            hash.value.bytes.front() ^= 1;
        const SaveGameManifest manifest{V<SaveSchemaVersion>(2), hash, {{layout, version, true, {self}}, {owner, schema, false, ids}}};
        const auto file = SaveArchiveContainerWriter::Write(header, manifest, chunks, V<ArchiveFormatVersion>(2));
        REQUIRE(file.HasValue());
        auto archive = SaveArchiveReader{}.Read(file.Value().Archive().bytes);
        REQUIRE(archive.HasValue());
        auto publication = Entry(1, fixture.generation).publication;
        publication.savedAtUnixMilliseconds = fixture.time;
        publication.playTimeNanoseconds = header.playTimeNanoseconds;
        publication.baseScene = header.baseScene;
        publication.saveSchema = manifest.saveSchemaVersion;
        publication.projectBuildId = header.projectBuildId;
        publication.canonicalState = hash;
        publication.archiveContent = archive.Value().Integrity().archiveContent;
        return {std::move(publication), std::move(archive).Value(), std::move(canonical).Value(), file.Value().Archive().bytes};
    }

    /** @brief Asserts successful edge creation with diagnostics before transferring ownership. */
    SaveDeltaSnapshot Edge(const Full &base, const Full &next) {
        auto edge = SaveDeltaSnapshot::Build(base.Source(), next.Source());
        if (edge.HasError())
            FAIL(edge.ErrorValue().code.Value());
        return std::move(edge).Value();
    }
}  // namespace

TEST_CASE("Scene delta replay reconstructs the full canonical stream after updates, removals and reinsertion", "[save][delta]") {
    const auto base = MakeFull({});
    const auto next = MakeFull({.generation = 2, .parent = 1, .values = {{1, 11}, {3, 30}}});
    const auto head = MakeFull({.generation = 3, .parent = 2, .values = {{1, 11}, {2, 23}, {3, 30}}});
    const std::array chain{Edge(base, next), Edge(next, head)};
    REQUIRE(chain[0].Tombstones().size() == 1);
    CHECK(chain[0].Tombstones().front() == Id<SaveRecordId>(2));
    CHECK(chain[0].Replacements().size() == 3);  // Two data records and the layout.
    CHECK(chain[1].Replacements().size() == 2);
    const auto result = SaveDeltaSnapshot::Materialize(base.Source(), chain, head.publication);
    REQUIRE(result.state.HasValue());
    CHECK_FALSE(result.recovery);
    CHECK(std::ranges::equal(result.state.Value().Bytes(), head.canonical.Bytes()));
    const auto unchanged = SaveDeltaSnapshot::Materialize(base.Source(), {}, base.publication);
    REQUIRE(unchanged.state.HasValue());
    CHECK(std::ranges::equal(unchanged.state.Value().Bytes(), base.canonical.Bytes()));
}

TEST_CASE("Delta equivalence ignores time and known compression but preserves exact artifacts and distinct generations", "[save][delta]") {
    const auto base = MakeFull({.time = 9999});
    const auto next = MakeFull({.generation = 2, .parent = 1, .time = 2, .compress = true});
    const std::array chain{Edge(base, next)};
    CHECK(chain[0].Base().generation != chain[0].Target().generation);
    CHECK(chain[0].Base().archiveContent != chain[0].Target().archiveContent);
    CHECK(chain[0].Base().canonicalState == chain[0].Target().canonicalState);
    CHECK(chain[0].Replacements().empty());
    CHECK(chain[0].Tombstones().empty());
    CHECK(SaveDeltaSnapshot::Materialize(base.Source(), chain, next.publication).state.HasValue());
    for (const auto &other : {Fixture{.time = 9998}, Fixture{.time = 9999, .compress = true}, Fixture{.generation = 4}}) {
        const auto wrong = MakeFull(other);
        CHECK(SaveDeltaSnapshot::Materialize(wrong.Source(), chain, next.publication).state.HasError());
    }
}

TEST_CASE("Delta construction requires compatible verified publications and a direct parent", "[save][delta]") {
    const auto base = MakeFull({});
    for (const auto &invalid :
         {Fixture{.generation = 2}, Fixture{.generation = 2, .parent = 3}, Fixture{.generation = 2, .parent = 1, .profile = 7},
          Fixture{.generation = 2, .parent = 1, .schema = 2}, Fixture{.generation = 2, .parent = 1, .corruptHash = true}}) {
        const auto next = MakeFull(invalid);
        CHECK(SaveDeltaSnapshot::Build(base.Source(), next.Source()).HasError());
    }
    auto next = MakeFull({.generation = 2, .parent = 1});
    next.publication.archiveContent.value.bytes[0] ^= 1;
    CHECK(SaveDeltaSnapshot::Build(base.Source(), next.Source()).HasError());
}

TEST_CASE("Delta replay rejects missing, cyclic, excessive and truncated chains with explicit recovery", "[save][delta]") {
    const auto base = MakeFull({});
    const auto next = MakeFull({.generation = 2, .parent = 1, .values = {{1, 12}, {2, 21}}});
    const auto head = MakeFull({.generation = 3, .parent = 2});
    const auto cycle = MakeFull({.generation = 1, .parent = 3});
    const std::array chain{Edge(base, next), Edge(next, head)};
    CHECK(SaveDeltaSnapshot::Materialize(base.Source(), std::span{chain}.first(1), head.publication).state.HasError());
    CHECK(SaveDeltaSnapshot::Materialize(base.Source(), std::span{chain}.last(1), head.publication).state.HasError());
    const std::array cyclic{Edge(base, next), Edge(next, head), Edge(head, cycle)};
    CHECK(SaveDeltaSnapshot::Materialize(base.Source(), cyclic, cycle.publication).state.HasError());
    for (const auto policy :
         {SaveDeltaPolicy{.maximumDepth = 1}, SaveDeltaPolicy{.maximumCanonicalBytes = 5}, SaveDeltaPolicy{.maximumReplayBytes = 300}}) {
        const auto result = SaveDeltaSnapshot::Materialize(base.Source(), chain, head.publication, policy);
        CHECK(result.state.HasError());
        CHECK(result.recovery == SaveDeltaRecovery::RequestFullSnapshot);
    }
    const auto rejected = SaveDeltaSnapshot::Materialize(base.Source(), chain, base.publication, {.onFailure = SaveDeltaRecovery::Reject});
    CHECK(rejected.state.HasError());
    CHECK(rejected.recovery == SaveDeltaRecovery::Reject);
    CHECK(SaveDeltaSnapshot::Materialize(base.Source(), chain, head.publication, {.maximumDepth = 2}).state.HasValue());
}

TEST_CASE("Opaque optional frames use exact stored representation even with an installed codec", "[save][delta]") {
    const auto base = MakeFull({.opaque = true});
    const auto next = MakeFull({.generation = 2, .parent = 1, .compress = true, .opaque = true});
    const std::array chain{Edge(base, next)};
    REQUIRE(chain[0].Replacements().size() == 2);
    CHECK(chain[0].Replacements().front().opaque.has_value());
    const auto result = SaveDeltaSnapshot::Materialize(base.Source(), chain, next.publication);
    REQUIRE(result.state.HasValue());
    CHECK(std::ranges::equal(result.state.Value().Bytes(), next.canonical.Bytes()));
}

TEST_CASE("A consumed edge cannot certify an otherwise unchanged generation hop", "[save][delta]") {
    const auto base = MakeFull({});
    const auto next = MakeFull({.generation = 2, .parent = 1});
    const auto head = MakeFull({.generation = 3, .parent = 2});
    std::array chain{Edge(base, next), Edge(next, head)};
    auto transferred = std::move(chain.front());
    CHECK_FALSE(chain.front().IsValid());
    CHECK(transferred.IsValid());
    const auto broken = SaveDeltaSnapshot::Materialize(base.Source(), chain, head.publication);
    CHECK(broken.state.HasError());
    CHECK(broken.recovery == SaveDeltaRecovery::RequestFullSnapshot);
    chain.front() = std::move(transferred);
    CHECK(SaveDeltaSnapshot::Materialize(base.Source(), chain, head.publication).state.HasValue());
}

TEST_CASE("Replay charges superseded bytes and accepts only up to the exact cumulative limit", "[save][delta]") {
    const auto base = MakeFull({});
    const auto next = MakeFull({.generation = 2, .parent = 1, .values = {{1, 12}, {2, 20}}});
    const auto head = MakeFull({.generation = 3, .parent = 2});
    const std::array chain{Edge(base, next), Edge(next, head)};
    std::uint64_t total = 0;
    for (const auto &entry : base.archive.Directory().Entries())
        total += entry.decodedByteLength;
    for (const auto &edge : chain) {
        REQUIRE(edge.Replacements().size() == 1);
        total += edge.Replacements().front().bytes.size();
    }
    const auto shortBudget = SaveDeltaSnapshot::Materialize(base.Source(), chain, head.publication, {.maximumReplayBytes = total - 1});
    CHECK(shortBudget.state.HasError());
    const auto exactBudget = SaveDeltaSnapshot::Materialize(base.Source(), chain, head.publication, {.maximumReplayBytes = total});
    REQUIRE(exactBudget.state.HasValue());
    CHECK(std::ranges::equal(exactBudget.state.Value().Bytes(), head.canonical.Bytes()));
}

TEST_CASE("Delta consolidation restores standalone replicas in ancestry order and protects held dependencies", "[save][delta]") {
    const auto base = MakeFull({.time = 400});
    const auto pin = MakeFull({.generation = 2, .parent = 1, .time = 300, .values = {{2, 20}}});
    const auto old = MakeFull({.generation = 3, .parent = 2, .time = 200});
    const auto latest = MakeFull({.generation = 4, .parent = 3, .time = 100, .values = {{1, 21}}});
    const auto head = MakeFull({.generation = 5, .parent = 4, .compress = true, .opaque = true});
    const std::array chain{Edge(base, pin), Edge(pin, old), Edge(old, latest), Edge(latest, head)};
    const std::array holds{pin.publication.generation};
    const SaveDeltaRepositoryView view{head.publication, holds};
    auto copy = *head.bytes;
    const std::array replicas{pin.Replica(), SaveDeltaReplica{head.publication.generation, copy}, latest.Replica()};
    const SaveDeltaMaintenancePolicy policy{.signature = {SaveSignaturePolicy::Disabled}, .keepPrevious = 1};
    const auto plan = SaveDeltaConsolidation::Prepare(base.Source(), chain, view, replicas, policy);
    REQUIRE(plan.HasValue());
    copy.clear();
    const auto backups = plan.Value().Backups();
    REQUIRE(backups.size() == 3);
    CHECK(backups[0].publication == head.publication);
    CHECK(backups[1].publication == latest.publication);
    CHECK(backups[2].publication == pin.publication);
    for (const auto &backup : backups) {
        const auto restored = SaveArchiveReader{}.Read(backup.bytes);
        REQUIRE(restored.HasValue());
        const auto drill = SaveDeltaSnapshot::Materialize({backup.publication, restored.Value()}, {}, backup.publication);
        REQUIRE(drill.state.HasValue());
        if (backup.publication == head.publication)
            CHECK(std::ranges::equal(drill.state.Value().Bytes(), head.canonical.Bytes()));
    }
    const auto allowed = plan.Value().Retirements(view);
    REQUIRE(allowed.HasValue());
    REQUIRE(allowed.Value().size() == 1);
    CHECK(allowed.Value().front() == old.publication.generation);
    CHECK(plan.Value().Retirements({latest.publication, holds}).HasError());
    CHECK(plan.Value().Retirements({head.publication, {}}).HasError());
    const std::array changed{old.publication.generation};
    CHECK(plan.Value().Retirements({head.publication, changed}).HasError());
}

TEST_CASE("Failed delta maintenance never invalidates the pinned active route", "[save][delta]") {
    const auto base = MakeFull({});
    const auto next = MakeFull({.generation = 2, .parent = 1, .values = {{1, 14}}});
    const auto head = MakeFull({.generation = 3, .parent = 2});
    const std::array chain{Edge(base, next), Edge(next, head)};
    std::array replicas{head.Replica(), next.Replica()};
    const auto total = head.bytes->size() + next.bytes->size();
    SaveDeltaMaintenancePolicy policy{.signature = {SaveSignaturePolicy::Disabled}, .keepPrevious = 1, .maximumBackupBytes = total};
    const auto prepare = [&](const SaveSlotPublicationMetadata &active, std::span<const SlotGenerationId> pins = {}) {
        return SaveDeltaConsolidation::Prepare(base.Source(), chain, {active, pins}, replicas, policy);
    };
    REQUIRE(prepare(head.publication).HasValue());
    SECTION("Incomplete and duplicate copies") {
        replicas.back() = replicas.front();
    }
    SECTION("Damaged older copy") {
        auto damaged = *next.bytes;
        damaged.at(SaveArchivePreambleByteLength) ^= std::byte{1};
        replicas.back().bytes = damaged;
        CHECK(prepare(head.publication).HasError());
        replicas.back() = next.Replica();
        policy.maximumBackupBytes = total - 1;
    }
    SECTION("Same logical state with unrelated archive identity") {
        replicas.front().bytes = *base.bytes;
    }
    SECTION("Stale head, missing hold and invalid retention depth") {
        CHECK(prepare(next.publication).HasError());
        const std::array unknown{Id<SlotGenerationId>(99)};
        CHECK(prepare(head.publication, unknown).HasError());
        policy.keepPrevious = 33;
    }
    SECTION("No unsigned fallback under required policy") {
        constexpr std::array scope{std::byte{1}};
        policy.signature = {SaveSignaturePolicy::Required, scope};
        const auto denied = prepare(head.publication);
        REQUIRE(denied.HasError());
        CHECK(denied.ErrorValue().code.Value() == SaveErrors::SignatureRequired.code.Value());
        policy.signature = {};
    }
    SECTION("Replay budget exhausted") {
        policy.replay.maximumDepth = 1;
    }
    CHECK(prepare(head.publication).HasError());
    const auto original = SaveDeltaSnapshot::Materialize(base.Source(), chain, head.publication);
    REQUIRE(original.state.HasValue());
    CHECK(std::ranges::equal(original.state.Value().Bytes(), head.canonical.Bytes()));
}

TEST_CASE("Consolidation requires matching archive facts even for standalone or reclassified generations", "[save][delta]") {
    const auto base = MakeFull({});
    const std::array replicas{base.Replica()};
    const SaveDeltaMaintenancePolicy policy{.signature = {SaveSignaturePolicy::Disabled}};
    auto active = base.publication;
    active.kind = SaveSlotKind::Recovery;
    const auto prepare = [&] {
        return SaveDeltaConsolidation::Prepare(base.Source(), {}, {active, {}}, replicas, policy);
    };
    const auto standalone = prepare();
    REQUIRE(standalone.HasValue());
    const auto retirements = standalone.Value().Retirements({active, {}});
    REQUIRE(retirements.HasValue());
    CHECK(retirements.Value().empty());
    SECTION("Capture timestamp") {
        ++active.savedAtUnixMilliseconds;
    }
    SECTION("Play time") {
        ++active.playTimeNanoseconds;
    }
    SECTION("Build provenance") {
        active.projectBuildId = "other";
    }
    CHECK(prepare().HasError());
}

TEST_CASE("Delta restore drills share one replay budget and reject duplicate holds", "[save][delta]") {
    const auto base = MakeFull({});
    const auto head = MakeFull({.generation = 2, .parent = 1});
    const std::array chain{Edge(base, head)};
    const std::array replicas{head.Replica(), base.Replica()};
    SaveDeltaMaintenancePolicy policy{.signature = {SaveSignaturePolicy::Disabled}};
    std::uint64_t total = 0;
    for (const auto &entry : base.archive.Directory().Entries())
        total += 2 * entry.decodedByteLength;
    const auto prepare = [&](std::span<const SlotGenerationId> pins) {
        return SaveDeltaConsolidation::Prepare(base.Source(), chain, {head.publication, pins}, replicas, policy);
    };
    policy.replay.maximumReplayBytes = total;
    const std::array both{base.publication.generation, head.publication.generation};
    const std::array swapped{head.publication.generation, base.publication.generation};
    const auto plan = prepare(both);
    REQUIRE(plan.HasValue());
    REQUIRE(plan.Value().Retirements({head.publication, swapped}).HasValue());
    const std::array duplicate{base.publication.generation, base.publication.generation};
    CHECK(prepare(duplicate).HasError());
    CHECK(plan.Value().Retirements({head.publication, duplicate}).HasError());
    --policy.replay.maximumReplayBytes;
    CHECK(prepare({}).HasError());
}
