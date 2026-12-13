#include "../runtime/save/SaveSlotLifecycleTestSupport.h"
#include "Horo/Application/SaveMigrationCopy.h"

namespace {
    using namespace Horo::Application;
    using namespace Horo::Runtime;
    using namespace Horo::Runtime::SaveSlotLifecycleTest;

    struct Upgrade final {
        Fixture native;
        int transforms{};
        int writes{};
        bool fail{};
        bool wrongFormat{};

        SaveUpgradeContext Context() {
            const auto one = V<ArchiveFormatVersion>(1);
            const auto two = V<ArchiveFormatVersion>(2);
            ArchiveMigrationStep step{.id = {"archive.v1.v2"},
                                      .from = one,
                                      .to = two,
                                      .migrate = [this, two](SaveMigrationCandidate state, const SaveMigrationStepContext &) {
                ++transforms;
                if (fail || state.archiveBytes.empty())
                    return Result<SaveMigrationCandidate>::Failure(MakeError(SaveErrors::MigrationCandidateInvalid));
                state.archiveFormatVersion = two;
                return Result<SaveMigrationCandidate>::Success(std::move(state));
            }};
            auto registry = SaveMigrationRegistry::Create(std::vector<SaveMigrationDefinition>{step}).Value();
            auto policy = UnknownPolicy();
            policy.archiveVersions = {.direct = {two, two}, .migrationSource = SaveVersionRange<ArchiveFormatVersionTag>{one, one}};
            return {*native.owner, registry.Snapshot().Value(), {policy, {}}, SaveUpgradePolicy::OneWay, 0};
        }

        SaveUpgradeWriter Writer() {
            return [this](const ValidatedSaveArchive &source, const SaveMigrationCandidate &candidate) {
                ++writes;
                std::vector<PreservedSaveChunk> chunks;
                for (const auto &entry : source.Directory().Entries()) {
                    const auto bytes = source.Payload().subspan(entry.offset, entry.storedByteLength);
                    chunks.push_back({entry, {bytes.begin(), bytes.end()}});
                }
                const auto version = wrongFormat ? source.Preamble().archiveFormatVersion : candidate.archiveFormatVersion;
                auto written = SaveArchiveContainerWriter::Write(source.Header(), source.Manifest(), chunks, version);
                if (written.HasError())
                    return Result<ImmutableSaveArchive>::Failure(written.ErrorValue());
                const auto bytes = written.Value().Bytes();
                return Result<ImmutableSaveArchive>::Success({std::make_shared<const std::vector<std::byte>>(bytes.begin(), bytes.end())});
            };
        }
    };

    TEST_CASE("An explicit migration upgrades a separate slot and retains the original across restart", "[save][migration][copy]") {
        Upgrade fixture;
        fixture.native.Import(4);
        const auto original = fixture.native.ExportBytes(4);
        const auto context = fixture.Context();
        const auto preview = PreviewSaveUpgrade(context, fixture.native.Target(4), Id<SaveGameSlotId>(5));
        REQUIRE(preview.HasValue());
        REQUIRE(preview.Value().Details().steps.size() == 1);
        CHECK(preview.Value().Details().steps.front().value == "archive.v1.v2");
        CHECK(fixture.transforms == 0);
        const auto upgraded = CommitSaveUpgrade(context, preview.Value(), true, fixture.Writer());
        if (upgraded.HasError())
            FAIL(upgraded.ErrorValue().message);
        REQUIRE(upgraded.Value().entry);
        CHECK(upgraded.Value().entry->publication.generation != preview.Value().Details().generation);
        CHECK(CommitSaveUpgrade(context, preview.Value(), true, fixture.Writer()).HasError());
        CHECK(fixture.transforms == 1);
        fixture.native.Reopen();
        CHECK(fixture.native.ExportBytes(4) == original);
        auto copy = ReadOwned(fixture.native.ExportBytes(5));
        CHECK(copy.Preamble().archiveFormatVersion.Value() == 2);
        CHECK(copy.Header().slot == Id<SaveGameSlotId>(5));
        CHECK(copy.Manifest().canonicalState == ReadOwned(original).Manifest().canonicalState);
    }

    TEST_CASE("Copy migration preserves unknown optional records across preview and confirmed repack", "[save][migration][copy]") {
        Upgrade fixture;
        fixture.native.Import(4, MakeArchiveWithUnknown().bytes);
        const auto original = fixture.native.ExportBytes(4);
        auto context = fixture.Context();
        auto &policy = context.support.compatibility;
        const bool installedWithOlderSchema = GENERATE(false, true);
        if (installedWithOlderSchema) {
            const auto one = V<ParticipantSchemaVersion>(1);
            policy.participants.push_back({.participant = SaveParticipantId::Parse("project.future.dlc.v1").Value(),
                                           .versions = {.direct = {one, one}},
                                           .required = false});
        }
        const auto preview = PreviewSaveUpgrade(context, fixture.native.Target(4), Id<SaveGameSlotId>(5));
        REQUIRE(preview.HasValue());
        CHECK_FALSE(CommitSaveUpgrade(context, preview.Value(), false, fixture.Writer()).HasValue());
        CHECK(fixture.transforms == 0);
        CHECK(fixture.writes == 0);
        CHECK_FALSE(fixture.native.Target(5).generation);
        const auto result = CommitSaveUpgrade(context, preview.Value(), true, fixture.Writer());
        REQUIRE(result.HasValue());
        CHECK(fixture.transforms == 1);
        CHECK(fixture.writes == 1);
        fixture.native.Reopen();
        CHECK(fixture.native.ExportBytes(4) == original);
        const auto copy = ReadOwned(fixture.native.ExportBytes(5));
        CHECK(copy.Preamble().archiveFormatVersion.Value() == 2);
        CHECK(VerifyUnknownDataRoundTrip(ReadOwned(original), copy, policy, 1024).HasValue());
    }

    TEST_CASE("Copy preflight rejects incompatible required records and over-budget optional preservation", "[save][migration][copy]") {
        Upgrade fixture;
        fixture.native.Import(4, MakeArchiveWithUnknown().bytes);
        const auto original = fixture.native.ExportBytes(4);
        auto context = fixture.Context();
        SECTION("unsupported required participant") {
            const auto two = V<ParticipantSchemaVersion>(2);
            context.support.compatibility.participants.front().versions.direct = {two, two};
        }
        SECTION("opaque bytes exceed preservation budget") {
            context.limits.maximumParticipantPayloadBytes = 2;
            context.limits.maximumTotalPayloadBytes = 2;
        }
        const auto preview = PreviewSaveUpgrade(context, fixture.native.Target(4), Id<SaveGameSlotId>(5));
        REQUIRE(preview.HasError());
        CHECK(fixture.transforms == 0);
        CHECK(fixture.writes == 0);
        CHECK(fixture.native.ExportBytes(4) == original);
        CHECK_FALSE(fixture.native.Target(5).generation);
    }

    TEST_CASE("Migration consent goes stale before any callback and failed staging never changes live slots", "[save][migration][copy]") {
        Upgrade fixture;
        fixture.native.Import(4);
        auto context = fixture.Context();
        const auto target = fixture.native.Target(4);
        auto preview = PreviewSaveUpgrade(context, target, Id<SaveGameSlotId>(5)).Value();
        bool confirm = true;
        SECTION("no consent") {
            confirm = false;
        }
        SECTION("registry replaced") {
            context.registry = SaveMigrationRegistry::Create({}).Value().Snapshot().Value();
        }
        SECTION("new source generation") {
            fixture.native.Import(4);
        }
        SECTION("occupied destination") {
            fixture.native.Import(5);
        }
        SECTION("policy changed") {
            context.policy = SaveUpgradePolicy::Reversible;
        }
        SECTION("migration callback failed") {
            fixture.fail = true;
        }
        SECTION("writer retained stale archive format") {
            fixture.wrongFormat = true;
        }
        const auto before = fixture.native.ExportBytes(4);
        const auto revision = fixture.native.Index().revision;
        const auto result = CommitSaveUpgrade(context, preview, confirm, fixture.Writer());
        REQUIRE(result.HasError());
        if (fixture.fail)
            CHECK(result.ErrorValue().message.find("archive.v1.v2") != std::string::npos);
        CHECK(fixture.transforms == (fixture.fail || fixture.wrongFormat ? 1 : 0));
        CHECK(fixture.writes == (fixture.wrongFormat ? 1 : 0));
        CHECK(fixture.native.Index().revision == revision);
        CHECK(fixture.native.ExportBytes(4) == before);
    }

    TEST_CASE("An interrupted copy upgrade preserves the recovery source and never exposes partial bytes", "[save][migration][copy]") {
        Upgrade fixture;
        fixture.native.Import(4);
        const auto original = fixture.native.ExportBytes(4);
        const auto context = fixture.Context();
        const auto preview = PreviewSaveUpgrade(context, fixture.native.Target(4), Id<SaveGameSlotId>(5)).Value();
        const auto kind = GENERATE(SaveSlotLifecycleFileKind::Generation, SaveSlotLifecycleFileKind::Catalog);
        fixture.native.InjectFailure(SaveSlotLifecycleIoStage::WriteProgress, kind);
        REQUIRE(CommitSaveUpgrade(context, preview, true, fixture.Writer()).HasError());
        CHECK(fixture.writes == 1);
        fixture.native.fault.enabled = false;
        fixture.native.Reopen();
        REQUIRE(fixture.native.owner->Reconcile(fixture.native.Access()).HasValue());
        REQUIRE(fixture.native.owner->Reconcile(fixture.native.Access()).HasValue());
        CHECK(fixture.native.ExportBytes(4) == original);
        CHECK_FALSE(fixture.native.Target(5).generation);
    }
}  // namespace
