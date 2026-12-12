#include "Horo/Runtime/Save/SaveArchiveContainerWriter.h"
#include "Horo/Runtime/Save/SaveDeltaSnapshot.h"
#include "SaveCatalogTestUtils.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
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
        return {std::move(publication), std::move(archive).Value(), std::move(canonical).Value()};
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
