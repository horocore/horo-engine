#pragma once

#include "Horo/Application/NavigationBakeService.h"
#include "Horo/Foundation/OperationStore.h"
#include "Horo/Navigation/Backends/RecastDetourProvider.h"
#include "NativeCacheFiles.h"
#include "NativePublicationFiles.h"
#include "navigation/IncrementalBakeFixture.h"
#include "navigation/NavigationPublicationEntropy.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <format>
#include <fstream>
#include <thread>

namespace Horo::Application::TestSupport {
    using Navigation::CreateRecastDetourNavigationMeshBuilder;
    using Navigation::DecodeNavigationCookedTileSet;
    using Navigation::NavigationCookedTileSet;

    /** @brief Owns only one freshly created private publication test directory. */
    struct PublicationDirectory {
        std::filesystem::path path =
            std::filesystem::current_path() /
            std::format("horo atomic publication ü {}", std::chrono::steady_clock::now().time_since_epoch().count());

        PublicationDirectory() {
            REQUIRE(std::filesystem::create_directory(path));
        }

        PublicationDirectory(const PublicationDirectory &) = delete;
        PublicationDirectory &operator=(const PublicationDirectory &) = delete;

        ~PublicationDirectory() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    };

    enum class PublicationFault {
        None,
        ArtifactWrite,
        ManifestWrite,
        CurrentWrite,
        GenerationRename,
        CurrentRename,
        AfterCurrentRename,
        AfterCurrentThrow,
        DirectorySync,
    };

    /** @brief Delegates all successful actions to the native durable filesystem and pauses at true disk boundaries. */
    class PublicationFiles final : public Horo::TestSupport::NativePublicationFiles {
    public:
        std::atomic<PublicationFault> fault{PublicationFault::None};
        std::atomic<bool> pauseBeforeCurrent{};
        std::atomic<bool> pauseAfterCurrent{};
        std::atomic<bool> beforeCurrentReached{};
        std::atomic<bool> afterCurrentReached{};
        std::atomic<bool> lockContended{};

        Result<ExclusiveFileLock> TryAcquireExclusive(const std::filesystem::path &path, std::string_view owner) override {
            auto acquired = native.TryAcquireExclusive(path, owner);
            if (acquired.HasError())
                lockContended.store(true);
            return acquired;
        }

        Result<void> WriteDurable(const std::filesystem::path &path, std::span<const std::byte> bytes) override {
            if (WriteFails(path))
                return InjectedFailure();
            auto written = native.WriteDurable(path, bytes);
            if (written.HasValue() && path.filename().string().starts_with("current.json") && HasGenerationPath(bytes)) {
                beforeCurrentReached.store(true);
                while (pauseBeforeCurrent.load())
                    std::this_thread::yield();
            }
            return written;
        }

        Result<void> AtomicReplace(const std::filesystem::path &prepared, const std::filesystem::path &destination) override {
            if (RenameFails(destination))
                return InjectedFailure();
            return native.AtomicReplace(prepared, destination);
        }

        Result<void> AtomicReplaceTracked(const std::filesystem::path &prepared, const std::filesystem::path &destination,
                                          AtomicFileReplacementReceipt &receipt) override {
            if (RenameFails(destination))
                return InjectedFailure();
            auto replaced = native.AtomicReplaceTracked(prepared, destination, receipt);
            if (receipt.WasCommitted() && destination.filename() == "current.json" && prepared.filename() == "current.json") {
                afterCurrentReached.store(true);
                while (pauseAfterCurrent.load())
                    std::this_thread::yield();
                if (fault.load() == PublicationFault::AfterCurrentRename)
                    return InjectedFailure();
                if (fault.load() == PublicationFault::AfterCurrentThrow)
                    throw 73;
            }
            return replaced;
        }

        Result<void> SyncDirectory(const std::filesystem::path &path) override {
            if (fault.load() == PublicationFault::DirectorySync)
                return InjectedFailure();
            return native.SyncDirectory(path);
        }

    private:
        [[nodiscard]] static Result<void> InjectedFailure() {
            return Result<void>::Failure(MakeError(Navigation::NavigationErrors::BakeInputFailed));
        }

        /** @brief Matches selector metadata in byte storage without aliasing it through character pointers. */
        [[nodiscard]] static bool HasGenerationPath(std::span<const std::byte> bytes) {
            constexpr std::string_view marker{"\"generationPath\""};
            return !std::ranges::search(bytes, std::as_bytes(std::span{marker.data(), marker.size()})).empty();
        }

        [[nodiscard]] bool WriteFails(const std::filesystem::path &path) const {
            using enum PublicationFault;
            const auto name = path.filename().string();
            return (fault.load() == ArtifactWrite && name.find(".cooked") != std::string::npos) ||
                   (fault.load() == ManifestWrite && name.starts_with("manifest.json")) ||
                   (fault.load() == CurrentWrite && name.starts_with("current.json"));
        }

        [[nodiscard]] bool RenameFails(const std::filesystem::path &path) const {
            return (fault.load() == PublicationFault::GenerationRename && path.parent_path().filename() == "generations") ||
                   (fault.load() == PublicationFault::CurrentRename && path.filename() == "current.json");
        }
    };

    /** @brief Releases a paused native callback even when a test assertion aborts. */
    struct PublicationPause {
        std::shared_ptr<PublicationFiles> files;

        explicit PublicationPause(std::shared_ptr<PublicationFiles> publicationFiles) : files(std::move(publicationFiles)) {}

        PublicationPause(const PublicationPause &) = delete;
        PublicationPause &operator=(const PublicationPause &) = delete;
        PublicationPause(PublicationPause &&) = delete;
        PublicationPause &operator=(PublicationPause &&) = delete;

        ~PublicationPause() {
            files->pauseBeforeCurrent.store(false);
            files->pauseAfterCurrent.store(false);
        }
    };

    [[nodiscard]] inline bool WaitFor(const std::atomic<bool> &reached) {
        for (std::size_t i = 0; i < 5000; ++i) {
            if (reached.load())
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return reached.load();
    }

    /** @brief Dedicated standard exception for optional history persistence fault injection. */
    struct PublicationHistoryFailure final : std::exception {
        /** @brief Describes the injected fault. @return Static diagnostic with no allocation. */
        [[nodiscard]] const char *what() const noexcept override {
            return "Optional publication history failure";
        }
    };

    /** @brief Throws only after the operation store has retained true terminal commit outcome. */
    class ThrowingPublicationHistorySink final : public IOperationHistorySink {
    public:
        std::atomic<bool> enabled{};
        bool nonstandard{};

        void AppendTerminal(const OperationRecord &) override {
            if (!enabled.load())
                return;
            if (nonstandard)
                throw 73;
            throw PublicationHistoryFailure{};
        }
    };

    /** @brief Owns process services before the facade so accepted jobs drain before private files disappear. */
    struct PublicationHarness {
        std::shared_ptr<PublicationFiles> files{std::make_shared<PublicationFiles>()};
        OperationStore operations;
        JobSystem jobs{{.workerCount = 2, .maxQueuedJobs = 16, .maxRetainedTerminalJobs = 32}};
        NavigationBakeServiceConfig config;
        std::unique_ptr<NavigationBakeService> service;
        Navigation::TestSupport::IncrementalBakeFixture fixture;

        explicit PublicationHarness(const std::filesystem::path &root, std::shared_ptr<IOperationHistorySink> history = {})
            : operations{8, 16, std::move(history)},
              config{.definition = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000001").Value(),
                     .artifactType = Assets::AssetTypeId::Parse("core.navmesh").Value(),
                     .target = AssetCookTargetId::Parse("headless-null").Value(),
                     .cacheFiles = Horo::TestSupport::NativeCacheFiles(root / "cache"),
                     .targetRoot = root / "cooked",
                     .builder = CreateRecastDetourNavigationMeshBuilder().Value(),
                     .files = files,
                     .budget = {.maximumConcurrentJobs = 1,
                                .maximumResidentBytes = 1024ULL * 1024ULL * 1024ULL,
                                .maximumTemporaryBytes = 128U * 1024U * 1024U,
                                .maximumWorkItems = 8,
                                .maximumWorkUnits = 1024ULL * 1024ULL * 1024ULL,
                                .childDrainTimeout = Duration::FromMilliseconds(2000)},
                     .cookLimits = {.maximumArtifactBytes = 8U * 1024U * 1024U},
                     .maximumCandidateBytes = 8U * 1024U * 1024U,
                     .sourceAuthority = std::make_shared<NavigationBakeSourceAuthority>(),
                     .newOperationId = NewPublicationOperationId} {
            REQUIRE(config.sourceAuthority->UpdateCurrent(fixture.revisions, fixture.Observations()).HasValue());
            auto created = NavigationBakeService::Create(config, operations, jobs);
            REQUIRE(created.HasValue());
            service = std::move(created).Value();
        }

        [[nodiscard]] OperationId Submit(const CancellationToken &cancellation = {}) {
            REQUIRE(config.sourceAuthority->UpdateCurrent(fixture.revisions, fixture.Observations()).HasValue());
            auto submitted = service->Submit({.input = fixture.Input(),
                                              .compatibility = fixture.compatibility,
                                              .tiles = fixture.Tiles(),
                                              .sources = fixture.Observations(),
                                              .cancellation = cancellation,
                                              .authoredSurfaces = fixture.SurfaceCatalog()});
            REQUIRE(submitted.HasValue());
            return submitted.Value();
        }

        [[nodiscard]] OperationRecord Terminal(const OperationId id) {
            for (std::size_t i = 0; i < 5000; ++i) {
                service->Pump();
                const auto snapshot = operations.SnapshotIfChanged(0);
                if (const auto found = std::ranges::find(snapshot->operations, id, &OperationRecord::id);
                    found != snapshot->operations.end() && found->finishedAt)
                    return *found;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            FAIL("Atomic navigation publication did not reach a terminal state");
            return {};
        }

        [[nodiscard]] Assets::AssetCookGeneration Current() const {
            auto current = Assets::ResolveCurrentCookGeneration(Horo::NativeDurableFileSystem{}, config.targetRoot, config.cookLimits);
            REQUIRE(current.HasValue());
            return std::move(current).Value();
        }

        [[nodiscard]] Assets::AssetCookGenerationContents Contents(const Assets::AssetCookGeneration &generation) const {
            auto contents = Assets::ReadCookGenerationContents(Horo::NativeDurableFileSystem{}, generation, config.maximumCandidateBytes,
                                                               config.cookLimits);
            REQUIRE(contents.HasValue());
            return std::move(contents).Value();
        }
    };

    [[nodiscard]] inline std::vector<std::uint8_t> PublicationBytes(const std::filesystem::path &path) {
        std::ifstream input(path, std::ios::binary);
        REQUIRE(input.is_open());
        return {std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
    }

    inline void WritePublicationBytes(const std::filesystem::path &path, std::span<const std::uint8_t> bytes) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        REQUIRE(output.is_open());
        output.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        REQUIRE(output.good());
    }

    [[nodiscard]] inline NavigationCookedTileSet DecodePublication(const PublicationHarness &harness,
                                                                   const Assets::AssetCookGeneration &generation) {
        const auto contents = harness.Contents(generation);
        const auto entry = std::ranges::find(contents.entries, harness.config.definition, &Assets::AssetCookManifestEntry::assetId);
        REQUIRE(entry != contents.entries.end());
        const auto index = static_cast<std::size_t>(entry - contents.entries.begin());
        auto envelope = Assets::DecodeCookedArtifact(contents.artifacts[index], harness.config.cookLimits);
        REQUIRE(envelope.HasValue());
        CHECK(envelope.Value().id == harness.config.definition);
        CHECK(envelope.Value().type == harness.config.artifactType);
        CHECK(envelope.Value().target == harness.config.target);
        CHECK(envelope.Value().payloadDigest == ComputeSha256(std::as_bytes(std::span{envelope.Value().payload})));
        auto tiles = DecodeNavigationCookedTileSet(envelope.Value().payload, harness.config.maximumCandidateBytes);
        REQUIRE(tiles.HasValue());
        CHECK(tiles.Value().inputFingerprint == envelope.Value().sourceDigest);
        return std::move(tiles).Value();
    }
}  // namespace Horo::Application::TestSupport
