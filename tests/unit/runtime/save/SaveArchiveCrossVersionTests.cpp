#include "SaveArchiveReaderTestHelpers.h"

#include <catch2/generators/catch_generators.hpp>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
    using namespace Horo::Runtime::ArchiveReaderTest;

    /** @brief Pin the reviewed historical captures independently of the current writer and compression library. */
    std::vector<std::byte> Golden(unsigned version) {
        const auto path =
            std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "tests/fixtures/save/archive-v1-v2" / (version == 1 ? "v1.hex" : "v2.hex");
        std::ifstream input{path};
        REQUIRE(input.good());
        std::vector<std::byte> bytes;
        std::string line;
        while (std::getline(input, line)) {
            if (line.ends_with('\r'))
                line.pop_back();
            if (line.size() % 2 || bytes.size() + line.size() / 2 > 2048)
                FAIL("Invalid archive corpus size");
            for (std::size_t offset = 0; offset < line.size(); offset += 2) {
                unsigned value{};
                const auto *pair = line.data() + offset;
                const auto parsed = std::from_chars(pair, pair + 2, value, 16);
                if (parsed.ec != std::errc{} || parsed.ptr != pair + 2)
                    FAIL("Invalid archive corpus hex pair");
                bytes.push_back(static_cast<std::byte>(value));
            }
        }
        REQUIRE(input.eof());
        REQUIRE(bytes.size() == (version == 1 ? 1907 : 1928));
        const auto digest = version == 1 ? "sha256:37ac271f085739647eea48437dc4b48a0567532cc2b479d4e9788e5e541a2f5b"
                                         : "sha256:c317e71f0769250f965acf9ac68948e604989140f9d69f955dba0d1996a0b343";
        REQUIRE(FormatSha256(ComputeSha256(bytes)) == digest);
        return bytes;
    }

    /** @brief This qualification release accepts both containers but migrates whole-save schemas one and two. */
    SaveMigrationSupportDescriptor Release() {
        auto policy = UnknownPolicy();
        policy.archiveVersions.direct.maximum = V<ArchiveFormatVersion>(2);
        policy.saveSchemaVersions = {.direct = {V<SaveSchemaVersion>(3), V<SaveSchemaVersion>(3)},
                                     .migrationSource =
                                         SaveVersionRange<SaveSchemaVersionTag>{V<SaveSchemaVersion>(1), V<SaveSchemaVersion>(2)}};
        return {std::move(policy), {}};
    }

    /** @brief Build a real verified source, including the exact bytes of the optional extension. */
    SaveMigrationSource Stage(unsigned version) {
        const auto bytes = Golden(version);
        const auto read = SaveArchiveReader{}.Read(bytes);
        REQUIRE(read.HasValue());
        const auto &archive = read.Value();
        const auto &manifest = archive.Manifest();
        const auto policy = Release().compatibility;
        REQUIRE(archive.Preamble().archiveFormatVersion.Value() == version);
        REQUIRE(EvaluateSaveCompatibility(archive.Preamble().archiveFormatVersion, archive.Header(), manifest, policy).disposition ==
                SaveCompatibilityDisposition::MigrationRequired);
        SaveMigrationSource source{.archiveFormatVersion = archive.Preamble().archiveFormatVersion,
                                   .saveSchemaVersion = manifest.saveSchemaVersion,
                                   .productCompatibility = archive.Header().productCompatibility,
                                   .archiveBytes = bytes};
        for (const auto &owner : manifest.participants)
            source.participants.push_back(
                {.participant = owner.participant, .schemaVersion = owner.schemaVersion, .required = owner.required});
        REQUIRE(RetainUnknownSaveData(archive, policy, source, 1024).HasValue());
        REQUIRE(RetainVerifiedSaveRecords(archive, policy, source).HasValue());
        REQUIRE(source.participants.size() == 2);
        REQUIRE(source.participants.front().records.size() == 1);
        REQUIRE(source.participants.back().preservedChunks.size() == 1);
        return source;
    }

    /** @brief A pair of independently observable sequential transforms and a single equivalent shortcut. */
    struct Route final {
        std::size_t calls{};
        bool interrupt{};

        SaveSchemaMigrationStep Step(const char *id, unsigned from, unsigned to) {
            return {.id = {id},
                    .from = V<SaveSchemaVersion>(from),
                    .to = V<SaveSchemaVersion>(to),
                    .migrate = [this, from, to](SaveMigrationCandidate state, const SaveMigrationStepContext &) {
                ++calls;
                auto &payload = state.participants.front().records.front().payload;
                if (from == 1)
                    payload.push_back(std::byte{2});
                if (to == 3)
                    payload.push_back(std::byte{3});
                state.saveSchemaVersion = V<SaveSchemaVersion>(to);
                if (interrupt && from == 2)
                    return Result<SaveMigrationCandidate>::Failure(MakeError(SaveErrors::OperationCancelled));
                return Result<SaveMigrationCandidate>::Success(std::move(state));
            }};
        }

        Result<SaveMigrationPlan> Plan(const SaveMigrationSource &source, bool checkpoint) {
            auto support = Release();
            const auto first = Step("schema.1_to_2", 1, 2);
            const auto second = Step("schema.2_to_3", 2, 3);
            std::vector<SaveMigrationDefinition> steps{first, second};
            if (checkpoint) {
                auto shortcut = Step("schema.1_to_3", 1, 3);
                shortcut.kind = SaveMigrationStepKind::Checkpoint;
                shortcut.equivalentSequentialSteps = {first.id, second.id};
                support.checkpoints.push_back({.id = shortcut.id,
                                               .axis = SaveMigrationAxis::SaveSchema,
                                               .equivalentSequentialSteps = shortcut.equivalentSequentialSteps});
                steps.push_back(shortcut);
            }
            auto registry = SaveMigrationRegistry::Create(steps);
            REQUIRE(registry.HasValue());
            auto frozen = registry.Value().Snapshot();
            REQUIRE(frozen.HasValue());
            return frozen.Value().Plan(source, support);
        }
    };

    TEST_CASE("Historical save archives survive verified staging and exact writer replay", "[save][archive][cross-version]") {
        const auto version = GENERATE(1U, 2U);
        const auto source = Stage(version);
        const auto archive = SaveArchiveReader{}.Read(source.archiveBytes).Value();
        const auto &opaque = source.participants.back().preservedChunks.front();
        CHECK(opaque.entry.codec == (version == 1 ? SaveChunkCodec::Raw : SaveChunkCodec::Deflate));
        CHECK(opaque.entry.decodedByteLength == (version == 1 ? 3 : 1024));
        const auto &known = source.participants.front().records.front();
        REQUIRE(known.record == Id<SaveRecordId>(20));
        REQUIRE(known.payload.size() == 4);
        const std::array chunks{PreservedSaveChunk{archive.Directory().Entries().front(), known.payload}, opaque};
        auto rewritten = SaveArchiveContainerWriter::Write(archive.Header(), archive.Manifest(), chunks, source.archiveFormatVersion);
        REQUIRE(rewritten.HasValue());
        CHECK(std::ranges::equal(rewritten.Value().Bytes(), source.archiveBytes));
        auto damaged = source.archiveBytes;
        damaged.pop_back();
        CHECK(SaveArchiveReader{}.Read(damaged).HasError());
        damaged = source.archiveBytes;
        damaged.back() ^= std::byte{1};
        CHECK(SaveArchiveReader{}.Read(damaged).HasError());
    }

    TEST_CASE("Interrupted historical migration rolls back and retry matches the declared checkpoint", "[save][migration][cross-version]") {
        const auto version = GENERATE(1U, 2U);
        const auto source = Stage(version);
        const auto original = source;
        Route route;
        const auto sequential = route.Plan(source, false);
        const auto checkpoint = route.Plan(source, true);
        REQUIRE(sequential.HasValue());
        REQUIRE(checkpoint.HasValue());
        REQUIRE(route.calls == 0);
        route.interrupt = true;
        const auto cancelled = SaveMigrationExecutor::Migrate(source, sequential.Value());
        REQUIRE(cancelled.HasError());
        CHECK(route.calls == 2);
        REQUIRE(cancelled.ErrorValue().cause.Get());
        CHECK(cancelled.ErrorValue().cause.Get()->code.Value() == SaveErrors::OperationCancelled.code.Value());
        CHECK(source == original);
        route.interrupt = false;
        const auto retried = SaveMigrationExecutor::Migrate(source, sequential.Value());
        REQUIRE(retried.HasValue());
        CHECK(route.calls == 4);
        const auto fast = SaveMigrationExecutor::Migrate(source, checkpoint.Value());
        REQUIRE(fast.HasValue());
        CHECK(route.calls == 5);
        CHECK(fast.Value() == retried.Value());
        CHECK(fast.Value().saveSchemaVersion.Value() == 3);
        CHECK(fast.Value().participants.front().records.front().payload.size() == 6);
        CHECK(fast.Value().participants.back() == source.participants.back());
        CHECK(source == original);
    }

    TEST_CASE("Newer save schemas are rejected before migration callbacks or partial staging", "[save][migration][cross-version]") {
        const auto source = Stage(GENERATE(1U, 2U));
        const auto archive = SaveArchiveReader{}.Read(source.archiveBytes).Value();
        auto manifest = archive.Manifest();
        manifest.saveSchemaVersion = V<SaveSchemaVersion>(4);
        const std::array chunks{PreservedSaveChunk{archive.Directory().Entries().front(),
                                                   source.participants.front().records.front().payload},
                                source.participants.back().preservedChunks.front()};
        auto written = SaveArchiveContainerWriter::Write(archive.Header(), manifest, chunks, source.archiveFormatVersion);
        REQUIRE(written.HasValue());
        const auto future = SaveArchiveReader{}.Read(written.Value().Bytes());
        REQUIRE(future.HasValue());
        const auto &input = future.Value();
        const auto decision =
            EvaluateSaveCompatibility(input.Preamble().archiveFormatVersion, input.Header(), input.Manifest(), Release().compatibility);
        CHECK(decision.disposition == SaveCompatibilityDisposition::Rejected);
        CHECK(decision.reason == SaveCompatibilityReason::UnsupportedSaveSchema);
        SaveMigrationSource pending{.archiveFormatVersion = input.Preamble().archiveFormatVersion,
                                    .saveSchemaVersion = input.Manifest().saveSchemaVersion,
                                    .productCompatibility = input.Header().productCompatibility};
        for (const auto &owner : input.Manifest().participants)
            pending.participants.push_back(
                {.participant = owner.participant, .schemaVersion = owner.schemaVersion, .required = owner.required});
        const auto original = pending;
        REQUIRE(RetainUnknownSaveData(input, Release().compatibility, pending, 1024).HasError());
        Route route;
        const auto rejected = route.Plan(pending, true);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == SaveErrors::MigrationUnsupportedNewer.code.Value());
        CHECK(route.calls == 0);
        CHECK(pending == original);
    }
}  // namespace
