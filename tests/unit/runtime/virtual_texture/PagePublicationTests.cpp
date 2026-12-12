#include "Horo/Application/VirtualTexturePublication.h"
#include "Horo/VirtualTexture/PageProvider.h"
#include "RecordingImmutableFiles.h"
#include "assets/AssetCookOutputFixture.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>

namespace Horo::VirtualTexture {
    namespace {
        namespace Support = Assets::OutputTestSupport;
        struct Project {
            Support::TempDir root;
            Support::PublicationFiles files;
            TestSupport::RecordingImmutableFiles storage;
            Assets::AssetCookCache cache{storage};
            std::array<std::byte, 192> pixels{};
            TargetProfile profile{Support::Target("headless-null"), 2, 192, pixels.size(), 3, true};
            ImportRequest request{Assets::AssetId::FromBytes({3}), 1, profile.target, 2,
                                  {ImportSchemaVersion, 64, 0, MipPolicy::BaseOnly, Compression::Lossless, Semantic::Mask},
                                  192, 1, PixelFormat::R8, pixels};
            PageCookOptions options{1, 12288, 65536, {}, ComputeSha256({})};
            std::uint8_t operation{};
            std::size_t maximumBytes{1024 * 1024};
            CancellationSource stop;
            bool cancelAtCommit{};

            Project() {
                files.root = root.path;
                pixels[64] = std::byte{1};
            }

            PageGenerationLease Cook() {
                auto result = CookPageGeneration(request, request.sourceRevision, profile, options, cache);
                REQUIRE(result.HasValue());
                return std::move(result).Value();
            }

            Result<Assets::AssetCookGeneration> Publish(const PageGenerationLease &prior, const PageGenerationLease &candidate) {
                auto lock = files.native.TryAcquireExclusive(root.path / ".cook-writer.lock", "virtual texture fixture");
                REQUIRE(lock.HasValue());
                Application::VirtualTexturePublication host{root.path, profile.target, options.limits, maximumBytes, {.files = &files}};
                host.policy.writerLease = &lock.Value();
                host.policy.newOperationId = [&] {
                    return Result<Assets::AssetId>::Success(Assets::AssetId::FromBytes({99, ++operation}));
                };
                host.policy.beforeCommit = [&] {
                    if (cancelAtCommit)
                        stop.RequestCancellation();
                    return Result<void>::Success();
                };
                return Application::PublishVirtualTexture(host, prior, candidate, stop.Token());
            }
        };
    }  // namespace

    TEST_CASE("Incremental texture cooks reuse identical page bytes with current generation evidence", "[vtx][publication]") {
        Project project;
        const auto first = project.Cook();
        REQUIRE(first->pages.size() == 3);
        CHECK(first->duplicatePages == 1);
        CHECK(first->reusedPages == 0);
        project.options.previous = first;
        project.pixels[64] = std::byte{4};
        ++project.request.sourceRevision;
        const auto next = project.Cook();
        CHECK(next->reusedPages == 1);
        CHECK(next->duplicatePages == 1);
        CHECK(next->pages[0].receipt.storedDigest == first->pages[0].receipt.storedDigest);
        CHECK(next->pages[1].receipt.storedDigest != first->pages[1].receipt.storedDigest);
        CHECK(next->pages[0].receipt.settingsDigest != first->pages[0].receipt.settingsDigest);
        CHECK(next->packs[0].key != first->packs[0].key);
        project.options.previous.reset();
        const auto cold = project.Cook();
        CHECK(cold->manifest.envelope == next->manifest.envelope);
        project.options.previous = first;
        project.request.settings.compression = Compression::Raw;
        CHECK(project.Cook()->reusedPages == 0);
    }

    TEST_CASE("Texture replacement removes obsolete packs and carries unrelated Assets bytes unchanged", "[vtx][publication][native]") {
        Project project;
        const auto other = Assets::AssetId::FromBytes({8});
        const auto unrelated = Support::MakePayload(other, 24);
        const std::array entries{Support::Entry(other, unrelated)};
        const std::array artifacts{unrelated};
        REQUIRE(Support::PublishFixture(project.root.path, project.profile.target, entries, artifacts).HasValue());
        const auto first = project.Cook();
        const auto pinned = project.Publish({}, first);
        REQUIRE(pinned.HasValue());
        CHECK(pinned.Value().artifactCount == 5);
        project.options.previous = first;
        project.options.pagesPerPack = 3;
        ++project.request.sourceRevision;
        const auto next = project.Cook();
        const auto published = project.Publish(first, next);
        REQUIRE(published.HasValue());
        CHECK(published.Value().artifactCount == 3);
        const auto contents = Assets::ReadCookGenerationContents(project.files, published.Value(), project.maximumBytes);
        REQUIRE(contents.HasValue());
        CHECK(std::ranges::count(contents.Value().artifacts, unrelated) == 1);
        CHECK(std::ranges::count(contents.Value().artifacts, next->manifest.envelope) == 1);
        CHECK(std::ranges::count(contents.Value().artifacts, next->packs.front().envelope) == 1);
        const auto prior = Assets::ReadCookGenerationContents(project.files, pinned.Value(), project.maximumBytes);
        REQUIRE(prior.HasValue());
        CHECK(std::ranges::count(prior.Value().artifacts, first->packs.back().envelope) == 1);
        CHECK(project.Publish(first, next).HasError());
        CHECK(project.Publish({}, first).HasError());
        CHECK(Assets::ResolveCurrentCookGeneration(project.files, project.root.path).Value().manifestDigest ==
              published.Value().manifestDigest);
    }

    TEST_CASE("Texture cancellation or publication failure never selects a partial replacement", "[vtx][publication][native]") {
        Project project;
        const auto first = project.Cook();
        const auto ready = project.Publish({}, first);
        REQUIRE(ready.HasValue());
        const auto pointer = Support::ReadText(project.root.path / "current.json");
        project.options.previous = first;
        project.pixels[0] = std::byte{11};
        ++project.request.sourceRevision;
        const auto next = project.Cook();
        SECTION("cancelled before recovery") { project.stop.RequestCancellation(); }
        SECTION("cancelled in final freshness check") { project.cancelAtCommit = true; }
        SECTION("writer fails while staging a pack") { project.files.fault = Support::PublicationFault::ArtifactWrite; }
        SECTION("atomic pointer write fails") { project.files.fault = Support::PublicationFault::PointerRename; }
        SECTION("generation budget exceeded") { project.maximumBytes = 1; }
        const auto rejected = project.Publish(first, next);
        REQUIRE(rejected.HasError());
        CHECK(Support::ReadText(project.root.path / "current.json") == pointer);
        CHECK(Assets::ResolveCurrentCookGeneration(project.files, project.root.path).Value().manifestDigest == ready.Value().manifestDigest);
        CHECK(Assets::ReadCookGenerationContents(project.files, ready.Value(), 65536).HasValue());
    }

    TEST_CASE("Only the selected native publication can authorize a replacement page provider", "[vtx][qualification][native]") {
        Project project;
        const auto first = project.Cook();
        const auto ready = project.Publish({}, first);
        REQUIRE(ready.HasValue());
        const Assets::FilesystemAssetProvider original{ready.Value().generationRoot};
        constexpr PageProviderLimits limits{1, 4096, 65536};
        const auto old = PageProvider::Create(original, first, limits);
        REQUIRE(old.HasValue());
        PageReadRequest request{old.Value()->Identity(), {0, 0, 0}, 1, 4096};
        auto read = old.Value()->BeginRead(request).Value();
        project.pixels[0] = std::byte{11};
        ++project.request.sourceRevision;
        const auto candidate = project.Cook();
        project.files.fault = Support::PublicationFault::PointerRename;
        REQUIRE(project.Publish(first, candidate).HasError());
        const auto current = Assets::ResolveCurrentCookGeneration(project.files, project.root.path);
        REQUIRE(current.HasValue());
        const Assets::FilesystemAssetProvider unchanged{current.Value().generationRoot};
        CHECK(PageProvider::Create(unchanged, candidate, limits).HasError());
        project.files.fault = {};
        const auto next = project.Publish(first, candidate);
        REQUIRE(next.HasValue());
        const Assets::FilesystemAssetProvider selected{next.Value().generationRoot};
        CHECK(PageProvider::Create(selected, first, limits).HasError());
        const auto opened = PageProvider::Create(selected, candidate, limits);
        REQUIRE(opened.HasValue());
        CHECK(opened.Value()->BeginRead(request).HasError());
        request.generation = opened.Value()->Identity();
        CHECK(opened.Value()->BeginRead(request).Value().Complete().Value().bytes.front() == std::byte{11});
        CHECK(read.Complete().Value().bytes.front() == std::byte{0});
    }

    TEST_CASE("Clean and incremental CPU page artifacts agree across target and codec profiles", "[vtx][qualification]") {
        for (const auto target : {"headless-null", "linux-x64", "windows-x64"}) {
            for (const auto compression : {Compression::Raw, Compression::Lossless}) {
                CAPTURE(target, static_cast<int>(compression));
                Project project;
                project.profile.target = project.request.target = Support::Target(target);
                project.request.settings.compression = compression;
                project.profile.supportsLossless = false;
                if (compression == Compression::Lossless) {
                    const auto denied = CookPageGeneration(project.request, 1, project.profile, project.options, project.cache);
                    REQUIRE(denied.HasError());
                    CHECK(project.storage.stores == 0);
                    project.profile.supportsLossless = true;
                }
                project.options.previous = project.Cook();
                project.pixels[64] = std::byte{98};
                ++project.request.sourceRevision;
                const auto incremental = project.Cook();
                CHECK(incremental->reusedPages == 1);
                project.options.previous.reset();
                const auto clean = project.Cook();
                REQUIRE(clean->manifest.envelope == incremental->manifest.envelope);
                REQUIRE(clean->packs.size() == incremental->packs.size());
                for (std::size_t i = 0; i < clean->packs.size(); ++i)
                    CHECK(clean->packs[i].envelope == incremental->packs[i].envelope);
            }
        }
    }

    TEST_CASE("A published texture can reopen without cook state and survive replacement", "[vtx][publication][native]") {
        Project project;
        auto initial = project.Cook();
        const auto first = project.Publish({}, initial);
        REQUIRE(first.HasValue());
        constexpr PageProviderLimits limits{1, 4096, 65536};
        PageOpenRequest request{initial->manifest.id, initial->manifest.digest, project.options.dependencyFingerprint,
                                project.profile, project.options.limits, project.options.maximumArtifactBytes};
        const Assets::FilesystemAssetProvider original{first.Value().generationRoot};
        auto opened = PageProvider::Open(original, request, limits);
        REQUIRE(opened.HasValue());
        const PageReadRequest read{opened.Value()->Identity(), {0, 1, 0}, 1, 4096};
        auto pending = opened.Value()->BeginRead(read);
        REQUIRE(pending.HasValue());
        project.pixels[64] = std::byte{23};
        ++project.request.sourceRevision;
        auto replacement = project.Cook();
        const auto next = project.Publish(initial, replacement);
        REQUIRE(next.HasValue());
        const Assets::FilesystemAssetProvider selected{next.Value().generationRoot};
        CHECK(PageProvider::Open(selected, request, limits).HasError());
        request.generation = replacement->manifest.digest;
        replacement.reset();
        initial.reset();
        project.pixels.fill(std::byte{0});
        auto current = PageProvider::Open(selected, request, limits);
        REQUIRE(current.HasValue());
        CHECK(current.Value()->BeginRead(read).HasError());
        const auto prior = std::move(pending).Value().Complete();
        REQUIRE(prior.HasValue());
        CHECK(prior.Value().bytes.front() == std::byte{1});
        auto refreshed = read;
        refreshed.generation = current.Value()->Identity();
        const auto result = current.Value()->BeginRead(refreshed).Value().Complete();
        REQUIRE(result.HasValue());
        CHECK(result.Value().bytes.front() == std::byte{23});
    }
}  // namespace Horo::VirtualTexture
