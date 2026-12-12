#include "../runtime/save/SaveArchiveReaderTestHelpers.h"
#include "Horo/Application/SaveRelease.h"
#include "Horo/Release/ReleaseCandidateVerification.h"
#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <span>

using namespace Horo;
using namespace Horo::Release;

namespace {
    class TemporaryCandidate final {
    public:
        TemporaryCandidate()
            : root(std::filesystem::temp_directory_path() /
                   ("horo-candidate-verification-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
            std::filesystem::create_directories(root / "bin");
        }

        ~TemporaryCandidate() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }

        std::filesystem::path root;
    };

    void WriteFile(const std::filesystem::path &path, const std::string_view bytes) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    ReleaseArtifactManifest Manifest(const bool signedCandidate) {
        ReleaseArtifactManifestData data;
        data.candidate = ReleaseCandidateId{42U};
        data.product = {DistributionProductKind::GameRuntime, {}};
        data.version = GameProductVersion{{1U, 2U, 3U, {}, {}}};
        data.sourceRevision = {"abc123"};
        data.platform = DistributionPlatform::Linux;
        data.architecture = DistributionArchitecture::X64;
        data.configuration = ReleaseBuildConfiguration::Shipping;
        data.build = {"build_42"};
        data.toolchainId = "clang_20";
        data.artifacts = {{"bin/game", ReleaseArtifactRole::Binary, 4U, ComputeSha256(std::as_bytes(std::span{"game", 4U}))}};
        if (signedCandidate)
            data.signing = {"test-signature", "test-publisher", "key-1", data.artifacts.front().digest};
        auto manifest = ReleaseArtifactManifest::Create(std::move(data));
        REQUIRE(manifest.HasValue());
        return std::move(manifest).Value();
    }

    class FakeSignatureVerifier final : public IReleaseCandidateSignatureVerifier {
    public:
        [[nodiscard]] Result<void> Verify(const std::filesystem::path &, const ReleaseArtifactManifest &) override {
            ++calls;
            return Result<void>::Success();
        }

        int calls{};
    };

    class FakeSmokeProbe final : public IReleaseCandidateSmokeProbe {
    public:
        explicit FakeSmokeProbe(const ReleaseCandidateSmokeKind kind) : kind_(kind) {}

        [[nodiscard]] ReleaseCandidateSmokeKind Kind() const noexcept override {
            return kind_;
        }

        [[nodiscard]] Result<void> Check(const std::filesystem::path &root, const ReleaseArtifactManifest &) override {
            ++calls;
            if (mutate)
                WriteFile(root / "bin/game", "evil");
            return Result<void>::Success();
        }

        int calls{};
        bool mutate{};

    private:
        ReleaseCandidateSmokeKind kind_;
    };
}  // namespace

TEST_CASE("Final candidate verification gates smoke probes on exact bytes and platform signature", "[release][verification]") {
    TemporaryCandidate candidate;
    auto manifest = Manifest(true);
    WriteFile(candidate.root / "bin/game", "game");
    WriteFile(candidate.root / "manifest.json", manifest.CanonicalJson());
    FakeSignatureVerifier signature;
    FakeSmokeProbe archive{ReleaseCandidateSmokeKind::ArchiveReadable};
    FakeSmokeProbe launch{ReleaseCandidateSmokeKind::InstallAndLaunch};
    IReleaseCandidateSmokeProbe *probes[]{&archive, &launch};
    const ReleaseCandidateSmokeKind required[]{ReleaseCandidateSmokeKind::ArchiveReadable, ReleaseCandidateSmokeKind::InstallAndLaunch};

    CHECK(VerifyReleaseCandidate(candidate.root, manifest, required, nullptr, probes).HasError());
    CHECK(archive.calls == 0);
    auto verified = VerifyReleaseCandidate(candidate.root, manifest, required, &signature, probes);
    REQUIRE(verified.HasValue());
    CHECK(verified.Value().Candidate() == manifest.Data().candidate);
    CHECK(verified.Value().ManifestDigest() == manifest.Digest());
    CHECK(verified.Value().Root() == candidate.root);
    CHECK(signature.calls == 1);
    CHECK(archive.calls == 1);
    CHECK(launch.calls == 1);

    WriteFile(candidate.root / "bin/game", "evil");
    CHECK(VerifyReleaseCandidate(candidate.root, manifest, required, &signature, probes).HasError());
    CHECK(signature.calls == 1);
    CHECK(archive.calls == 1);
}

TEST_CASE("Final candidate verification rejects missing or duplicate required checks and smoke mutations", "[release][verification]") {
    TemporaryCandidate candidate;
    auto manifest = Manifest(false);
    WriteFile(candidate.root / "bin/game", "game");
    WriteFile(candidate.root / "manifest.json", manifest.CanonicalJson());
    FakeSmokeProbe archive{ReleaseCandidateSmokeKind::ArchiveReadable};
    IReleaseCandidateSmokeProbe *probes[]{&archive};
    const ReleaseCandidateSmokeKind duplicate[]{ReleaseCandidateSmokeKind::ArchiveReadable, ReleaseCandidateSmokeKind::ArchiveReadable};
    const ReleaseCandidateSmokeKind missing[]{ReleaseCandidateSmokeKind::InstallAndLaunch};
    const ReleaseCandidateSmokeKind required[]{ReleaseCandidateSmokeKind::ArchiveReadable};

    CHECK(VerifyReleaseCandidate(candidate.root, manifest, duplicate, nullptr, probes).HasError());
    CHECK(VerifyReleaseCandidate(candidate.root, manifest, missing, nullptr, probes).HasError());
    CHECK(archive.calls == 0);

    archive.mutate = true;
    CHECK(VerifyReleaseCandidate(candidate.root, manifest, required, nullptr, probes).HasError());
    CHECK(archive.calls == 1);
}

TEST_CASE("A runtime-save candidate cannot skip its compatibility gate", "[release][verification][save]") {
    TemporaryCandidate candidate;
    auto data = Manifest(false).Data();
    data.runtimeFeatures.push_back("runtime-save");
    WriteFile(candidate.root / "bin/game", "game");
    FakeSmokeProbe archive{ReleaseCandidateSmokeKind::ArchiveReadable};
    IReleaseCandidateSmokeProbe *probes[]{&archive};
    const ReleaseCandidateSmokeKind required[]{ReleaseCandidateSmokeKind::ArchiveReadable};
    for (const bool declared : {false, true}) {
        if (declared)
            data.extensions.push_back({"horo.saveCompatibility", 1, "{}"});
        const auto manifest = ReleaseArtifactManifest::Create(data).Value();
        WriteFile(candidate.root / "manifest.json", manifest.CanonicalJson());
        CHECK(VerifyReleaseCandidate(candidate.root, manifest, required, nullptr, probes).HasError());
    }
}

namespace {
    using namespace Horo::Application;
    namespace Golden = Horo::Runtime::ArchiveReaderTest;

    class PackageReader final : public ISaveReleaseReader {
    public:
        Result<SaveReleaseObservation> Observe(const std::filesystem::path &root, const ReleaseArtifactManifest &manifest,
                                               std::span<const std::byte> bytes) override {
            ++calls;
            if (calls == 1 && onFirstLaunch)
                onFirstLaunch();
            REQUIRE(std::filesystem::is_regular_file(root / "bin/game"));
            const auto admitted = Runtime::SaveArchiveReader{}.Read(bytes);
            REQUIRE(admitted.HasValue());
            const auto &archive = admitted.Value();
            const auto record = archive.SelectChunk(archive.Manifest().participants.front().chunks.front());
            REQUIRE(record.HasValue());
            REQUIRE(record.Value().has_value());
            const auto action = migrateLegacy && archive.Preamble().archiveFormatVersion.Value() == 1 ? SaveReleaseAction::Migrate
                                                                                                      : SaveReleaseAction::Read;
            return Result<SaveReleaseObservation>::Success(
                {stale ? Sha256Digest{} : manifest.Digest(), ComputeSha256(bytes), action,
                 wrongState ? Runtime::CanonicalStateHash{} : archive.Manifest().canonicalState});
        }

        int calls{};
        bool stale{};
        bool wrongState{};
        bool migrateLegacy{};
        std::function<void()> onFirstLaunch;
    };

    SaveReleaseProfile Profile(std::span<const SaveReleaseFixture> corpus) {
        const auto policy = Golden::UnknownPolicy();
        return {.policy = policy,
                .writeArchive = policy.archiveVersions.direct.maximum,
                .writeSchema = policy.saveSchemaVersions.direct.maximum,
                .product = policy.productVersions.direct.maximum,
                .catalog = Golden::Digest(42),
                .corpus = corpus};
    }

    ReleaseArtifactManifest WithSaves(const SaveReleaseProfile &profile) {
        auto data = Manifest(false).Data();
        data.runtimeFeatures.push_back("runtime-save");
        data.extensions.push_back(SaveReleaseMetadata(profile).Value());
        return ReleaseArtifactManifest::Create(std::move(data)).Value();
    }
}  // namespace

TEST_CASE("Save release verification binds the packaged reader to historical content and the candidate", "[release][save]") {
    TemporaryCandidate candidate;
    auto golden = Golden::MakeArchive();
    const auto digest = ComputeSha256(golden.bytes);
    CHECK(FormatSha256(digest) == "sha256:e74b08e159bde4ac34adee2b35bd90e6598a4ff803ea9a0fb4154ed4f6cbaaf9");
    const std::array corpus{SaveReleaseFixture{golden.bytes, digest, SaveReleaseAction::Read, Golden::Manifest().canonicalState}};
    auto profile = Profile(corpus);
    const auto manifest = WithSaves(profile);
    WriteFile(candidate.root / "bin/game", "game");
    WriteFile(candidate.root / "manifest.json", manifest.CanonicalJson());
    const auto parsed = ReleaseArtifactManifest::ParseCanonical(manifest.CanonicalJson());
    REQUIRE(parsed.HasValue());
    PackageReader reader;
    SaveReleaseProbe gate(profile, reader);
    IReleaseCandidateSmokeProbe *probes[]{&gate};
    const ReleaseCandidateSmokeKind required[]{gate.Kind()};
    auto verify = [&] {
        return VerifyReleaseCandidate(candidate.root, parsed.Value(), required, nullptr, probes);
    };
    REQUIRE(verify().HasValue());
    CHECK(reader.calls == 1);
    SECTION("corrupt golden is rejected before launch") {
        golden.bytes.back() ^= std::byte{1};
    }
    SECTION("replacement artifact fails exact tree check") {
        WriteFile(candidate.root / "bin/game", "oops");
    }
    SECTION("changed catalog invalidates signed metadata") {
        profile.catalog = Golden::Digest(3);
    }
    SECTION("different release cannot replay evidence") {
        reader.stale = true;
    }
    SECTION("content mismatch is typed") {
        reader.wrongState = true;
        const auto failed = verify();
        REQUIRE(failed.HasError());
        CHECK(failed.ErrorValue().code.Value() == Runtime::SaveErrors::CanonicalStateHashMismatch.code.Value());
        return;
    }
    REQUIRE(verify().HasError());
    CHECK(reader.calls == (reader.stale ? 2 : 1));
}

TEST_CASE("The save corpus covers writer and historical migrations without implicit support loss", "[release][save]") {
    TemporaryCandidate candidate;
    WriteFile(candidate.root / "bin/game", "game");
    const auto one = Golden::MakeArchive();
    const std::vector<std::byte> payload(512, std::byte{3});
    const auto two = Golden::MakeCompressedArchive(payload);
    const auto state = Golden::Manifest().canonicalState;
    std::array corpus{SaveReleaseFixture{one.bytes, ComputeSha256(one.bytes), SaveReleaseAction::Migrate, state},
                      SaveReleaseFixture{two.bytes, ComputeSha256(two.bytes), SaveReleaseAction::Read, state}};
    auto profile = Profile(corpus);
    auto &versions = profile.policy.archiveVersions;
    versions.migrationSource = versions.direct;
    profile.writeArchive = Golden::V<Runtime::ArchiveFormatVersion>(2);
    versions.direct = {profile.writeArchive, profile.writeArchive};
    profile.migration = SaveReleaseMigration::OneWay;
    REQUIRE(SaveReleaseMetadata(profile).HasError());
    profile.decision = Golden::Digest(9);
    PackageReader reader;
    SaveReleaseProbe gate(profile, reader);
    auto verify = [&] {
        return gate.Check(candidate.root, WithSaves(profile));
    };
    REQUIRE(verify().HasError());
    reader.migrateLegacy = true;
    REQUIRE(verify().HasValue());
    profile.corpus = std::span{corpus}.last(1);
    REQUIRE(verify().HasError());
    profile.corpus = corpus;
    profile.decision.reset();
    profile.migration = SaveReleaseMigration::Unsupported;
    versions.migrationSource.reset();
    corpus[0].expected = SaveReleaseAction::Drop;
    corpus[0].restored = {};
    REQUIRE(SaveReleaseMetadata(profile).HasError());
    profile.decision = Golden::Digest(8);
    REQUIRE(SaveReleaseMetadata(profile).HasValue());
    REQUIRE(verify().HasError());
}

TEST_CASE("Packaged save evidence remains pinned while the launcher refreshes its inventory", "[release][save]") {
    TemporaryCandidate candidate;
    WriteFile(candidate.root / "bin/game", "game");
    const auto one = Golden::MakeArchive("1.2.3-preview.4");
    auto two = Golden::MakeArchive("1.2.3-preview.5");
    const auto state = Golden::Manifest().canonicalState;
    std::array corpus{SaveReleaseFixture{one.bytes, ComputeSha256(one.bytes), SaveReleaseAction::Read, state},
                      SaveReleaseFixture{two.bytes, ComputeSha256(two.bytes), SaveReleaseAction::Read, state}};
    REQUIRE(corpus[0].digest != corpus[1].digest);
    auto profile = Profile(corpus);
    const auto manifest = WithSaves(profile);
    PackageReader reader;
    SaveReleaseProbe gate(profile, reader);
    SECTION("a changed expected result cannot approve a different restored state") {
        reader.wrongState = true;
        reader.onFirstLaunch = [&] {
            for (auto &entry : corpus)
                entry.restored = {};
        };
        const auto verified = gate.Check(candidate.root, manifest);
        REQUIRE(verified.HasError());
        CHECK(verified.ErrorValue().code.Value() == Runtime::SaveErrors::CanonicalStateHashMismatch.code.Value());
        CHECK(reader.calls == 1);
    }
    SECTION("a replaced future fixture is rejected before the second launch") {
        REQUIRE(one.bytes.size() == two.bytes.size());
        reader.onFirstLaunch = [&] {
            std::ranges::copy(one.bytes, two.bytes.begin());
            corpus[1].digest = ComputeSha256(two.bytes);
        };
        const auto verified = gate.Check(candidate.root, manifest);
        REQUIRE(verified.HasError());
        CHECK(verified.ErrorValue().code.Value() == Runtime::SaveErrors::ArchiveContentHashMismatch.code.Value());
        CHECK(reader.calls == 1);
    }
}
