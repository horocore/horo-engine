#include "Horo/Application/VirtualTexturePublication.h"
#include "Horo/VirtualTexture/PageProvider.h"
#include "RecordingImmutableFiles.h"
#include "assets/AssetCookOutputFixture.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <functional>
#include <memory>
#include <utility>

namespace Horo::VirtualTexture {
    namespace {
        namespace Support = Assets::OutputTestSupport;

        /** @brief Runs a host action after the selected read, starting with the manifest. */
        struct ArchiveReader final : TestSupport::NativePublicationFiles {
            mutable std::size_t reads{};
            std::size_t checkpoint{1};
            std::function<void()> onRead;
            CancellationSource *cancelAtManifestInspection{};

            Result<std::optional<FileEntryInfo>> InspectEntry(const std::filesystem::path &path) const override {
                auto entry = native.InspectEntry(path);
                if (cancelAtManifestInspection && path.filename() == "manifest.json")
                    cancelAtManifestInspection->RequestCancellation();
                return entry;
            }

            Result<std::vector<std::uint8_t>> ReadFileBounded(const std::filesystem::path &path, std::size_t maximum,
                                                              const CancellationToken &stop) const override {
                auto bytes = native.ReadFileBounded(path, maximum, stop);
                if (++reads == checkpoint)
                    onRead();
                return bytes;
            }
        };

        struct Project {
            Support::TempDir root;
            Support::PublicationFiles files;
            TestSupport::RecordingImmutableFiles storage;
            Assets::AssetCookCache cache{storage};
            std::array<std::byte, 192> pixels{};
            TargetProfile profile{Support::Target("headless-null"), 2, 192, pixels.size(), 3, true};
            ImportRequest request{Assets::AssetId::FromBytes({3}),
                                  1,
                                  profile.target,
                                  2,
                                  {ImportSchemaVersion, 64, 0, MipPolicy::BaseOnly, Compression::Lossless, Semantic::Mask},
                                  192,
                                  1,
                                  PixelFormat::R8,
                                  pixels};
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

            Result<Assets::AssetCookGeneration> Publish(const PageGenerationLease &prior, const PageGenerationLease &candidate,
                                                        std::function<Result<void>()> afterWriterAcquired = {}) {
                auto lock = files.native.TryAcquireExclusive(root.path / ".cook-writer.lock", "virtual texture fixture");
                REQUIRE(lock.HasValue());
                Application::VirtualTexturePublication host{root.path, profile.target, options.limits, maximumBytes, {.files = &files}};
                host.policy.writerLease = &lock.Value();
                host.policy.afterWriterAcquired = std::move(afterWriterAcquired);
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

    TEST_CASE("Texture publication pins the admitted leases across the writer checkpoint", "[vtx][publication][native]") {
        Project project;
        auto previous = project.Cook();
        REQUIRE(project.Publish({}, previous).HasValue());
        ++project.request.sourceRevision;
        const auto current = project.Cook();
        const auto ready = project.Publish(previous, current);
        REQUIRE(ready.HasValue());
        ++project.request.sourceRevision;
        auto candidate = project.Cook();
        SECTION("rebinding the caller's stale base cannot authorize replacement") {
            const auto rejected = project.Publish(previous, candidate, [&] {
                previous = current;
                return Result<void>::Success();
            });
            REQUIRE(previous == current);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        }
        SECTION("dropping the caller's last candidate lease cannot invalidate a pending publication") {
            const std::weak_ptr<const PageGeneration> observed = candidate;
            const auto rejected = project.Publish(current, candidate, [&] {
                candidate.reset();
                CHECK_FALSE(observed.expired());
                return Result<void>::Failure(MakeError(ExtractionCancelled));
            });
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
            CHECK(observed.expired());
        }
        const auto selected = Assets::ResolveCurrentCookGeneration(project.files, project.root.path);
        REQUIRE(selected.HasValue());
        CHECK(selected.Value().manifestDigest == ready.Value().manifestDigest);
        CHECK(Assets::ReadCookGenerationContents(project.files, ready.Value(), project.maximumBytes).HasValue());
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
        SECTION("cancelled before recovery") {
            project.stop.RequestCancellation();
        }
        SECTION("cancelled in final freshness check") {
            project.cancelAtCommit = true;
        }
        SECTION("writer fails while staging a pack") {
            project.files.fault = Support::PublicationFault::ArtifactWrite;
        }
        SECTION("atomic pointer write fails") {
            project.files.fault = Support::PublicationFault::PointerRename;
        }
        SECTION("generation budget exceeded") {
            project.maximumBytes = 1;
        }
        const auto rejected = project.Publish(first, next);
        REQUIRE(rejected.HasError());
        CHECK(Support::ReadText(project.root.path / "current.json") == pointer);
        CHECK(Assets::ResolveCurrentCookGeneration(project.files, project.root.path).Value().manifestDigest ==
              ready.Value().manifestDigest);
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

    TEST_CASE("Multi-mip recooks match independent caches and reject mixed pack generations", "[vtx][qualification][recook]") {
        const auto target = GENERATE("headless-null", "linux-x64", "windows-x64");
        const auto codec = GENERATE(Compression::Raw, Compression::Lossless);
        CAPTURE(target, static_cast<int>(codec));
        Project project;
        project.profile.target = project.request.target = Support::Target(target);
        project.profile.formats = PageFormats::R8Only;
        project.profile.maxPages = 16;
        project.request.settings.mips = MipPolicy::FullChain;
        project.request.settings.compression = codec;
        project.options.maximumRawBytes = 65536;
        project.options.maximumArtifactBytes = 131072;
        project.options.pagesPerPack = 3;
        auto previous = project.Cook();
        for (const auto index : {0U, 65U, 191U}) {
            CAPTURE(index);
            project.options.previous = previous;
            project.pixels[index] = std::byte{127};
            ++project.request.sourceRevision;
            const auto next = project.Cook();
            REQUIRE(next->reusedPages > 0);
            REQUIRE(next->packs.size() > 1);

            TestSupport::RecordingImmutableFiles freshStorage;
            Assets::AssetCookCache freshCache{freshStorage};
            auto cleanOptions = project.options;
            cleanOptions.previous.reset();
            const auto clean =
                CookPageGeneration(project.request, project.request.sourceRevision, project.profile, cleanOptions, freshCache);
            REQUIRE(clean.HasValue());
            CHECK(clean.Value()->reusedPages == 0);
            CHECK(clean.Value()->manifest.envelope == next->manifest.envelope);
            REQUIRE(clean.Value()->packs.size() == next->packs.size());
            Assets::MemoryAssetProvider published;
            published.Insert(next->manifest.id, next->manifest.envelope);
            for (std::size_t i = 0; i < next->packs.size(); ++i) {
                CHECK(clean.Value()->packs[i].envelope == next->packs[i].envelope);
                published.Insert(next->packs[i].id, next->packs[i].envelope);
            }

            const PageOpenRequest selection{next->manifest.id, next->manifest.digest, cleanOptions.dependencyFingerprint,
                                            project.profile,   cleanOptions.limits,   cleanOptions.maximumArtifactBytes};
            constexpr PageProviderLimits limits{1, 4096, 65536};
            const auto pinned = PageProvider::Open(published, selection, limits);
            REQUIRE(pinned.HasValue());
            const auto &last = next->packs.back();
            published.Insert(last.id, previous->packs.back().envelope);
            const auto rejected = PageProvider::Open(published, selection, limits);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
            REQUIRE(pinned.Value()->Load(last.id, {}).Value() == last.envelope);
            published.Insert(last.id, last.envelope);
            CHECK(PageProvider::Open(published, selection, limits).HasValue());
            previous = next;
        }
    }

    TEST_CASE("A published texture can reopen without cook state and survive replacement", "[vtx][publication][native]") {
        Project project;
        auto initial = project.Cook();
        const auto first = project.Publish({}, initial);
        REQUIRE(first.HasValue());
        constexpr PageProviderLimits limits{1, 4096, 65536};
        PageOpenRequest request{initial->manifest.id, initial->manifest.digest, project.options.dependencyFingerprint,
                                project.profile,      project.options.limits,   project.options.maximumArtifactBytes};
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

    TEST_CASE("Release reachability expands a texture into its own optional chunk only", "[vtx][publication][archive]") {
        Project project;
        const auto mesh = Assets::AssetId::FromBytes({8});
        const auto unused = Assets::AssetId::FromBytes({9});
        const std::array artifacts{Support::MakePayload(mesh, 24), Support::MakePayload(unused, 32)};
        const std::array entries{Support::Entry(mesh, artifacts[0]), Support::Entry(unused, artifacts[1])};
        REQUIRE(Support::PublishFixture(project.root.path, project.profile.target, entries, artifacts).HasValue());
        const auto texture = project.Cook();
        const auto published = project.Publish({}, texture);
        REQUIRE(published.HasValue());
        const auto base = Assets::AssetChunkId::Parse("base").Value();
        const auto detail = Assets::AssetChunkId::Parse("detail").Value();
        const std::array chunks{Assets::AssetChunkDefinition{.id = base, .assets = {mesh}},
                                Assets::AssetChunkDefinition{.id = detail,
                                                             .kind = Assets::AssetChunkKind::Optional,
                                                             .assets = {texture->manifest.id},
                                                             .dependencies = {base},
                                                             .mountPriority = 1}};
        const auto roots = Assets::AssetChunkPlan::Create(chunks).Value();
        const std::array selected{texture};
        const auto stage = [&] {
            return Application::StageVirtualTextureArchive(project.files, published.Value(), roots, selected, {});
        };
        const auto package = stage();
        REQUIRE(package.HasValue());
        CHECK(package.Value().cookManifest == published.Value().manifestDigest);
        CHECK(roots.Chunks()[1].assets.size() == 1);
        CHECK(package.Value().plan.Chunks()[1].assets.size() == texture->packs.size() + 1);
        CHECK(package.Value().plan.Chunks()[1].dependencies == std::vector{base});
        CHECK(stage().Value().bytes == package.Value().bytes);
        const auto open = [&](std::span<const Assets::AssetChunkId> mounted) {
            return Assets::AssetArchiveProvider::OpenSelected(package.Value().bytes, project.profile.target, package.Value().plan, mounted,
                                                              published.Value().manifestDigest);
        };
        const auto ordinary = open(std::array{base});
        REQUIRE(ordinary.HasValue());
        CHECK(ordinary.Value().Load(mesh, {}).Value() == artifacts[0]);
        CHECK_FALSE(ordinary.Value().Exists(texture->manifest.id, {}).Value());
        for (const auto &pack : texture->packs)
            CHECK_FALSE(ordinary.Value().Exists(pack.id, {}).Value());
        const auto mounted = open(std::array{base, detail});
        REQUIRE(mounted.HasValue());
        CHECK_FALSE(mounted.Value().Exists(unused, {}).Value());
        const PageOpenRequest request{texture->manifest.id, texture->manifest.digest, project.options.dependencyFingerprint,
                                      project.profile,      project.options.limits,   project.options.maximumArtifactBytes};
        auto provider = PageProvider::Open(mounted.Value(), request, {1, 4096, 65536});
        REQUIRE(provider.HasValue());
        const PageReadRequest read{provider.Value()->Identity(), {0, 1, 0}, 1, 4096};
        CHECK(provider.Value()->BeginRead(read).Value().Complete().Value().bytes.front() == std::byte{1});
    }

    TEST_CASE("Texture staging retains the admitted leases and receipt through host reads", "[vtx][publication][staging]") {
        Project project;
        std::array selected{project.Cook()};
        auto receipt = project.Publish({}, selected.front()).Value();
        const auto digest = receipt.manifestDigest;
        const Assets::AssetChunkDefinition chunk{.id = Assets::AssetChunkId::Parse("base").Value(),
                                                 .assets = {selected.front()->manifest.id}};
        const auto roots = Assets::AssetChunkPlan::Create(std::array{chunk}).Value();
        const auto control = Application::StageVirtualTextureArchive(project.files, receipt, roots, selected, {});
        REQUIRE(control.HasValue());

        ArchiveReader reader;
        const std::weak_ptr<const PageGeneration> generation = selected.front();
        reader.onRead = [&] {
            selected.front().reset();
            receipt.manifestDigest = {};
            REQUIRE_FALSE(generation.expired());
        };
        const auto staged = Application::StageVirtualTextureArchive(reader, receipt, roots, selected, {});
        REQUIRE(staged.HasValue());
        CHECK(reader.reads > 1);
        CHECK(staged.Value().cookManifest == digest);
        CHECK(staged.Value().bytes == control.Value().bytes);
        CHECK(generation.expired());
        CHECK(Application::StageVirtualTextureArchive(project.files, receipt, roots, selected, {}).HasError());
    }

    TEST_CASE("Virtual texture release staging rejects stale or incomplete selections atomically", "[vtx][publication][archive]") {
        Project project;
        const auto texture = project.Cook();
        const auto published = project.Publish({}, texture);
        REQUIRE(published.HasValue());
        std::vector<PageGenerationLease> selected{texture};
        Assets::AssetArchiveLimits limits;
        Assets::AssetChunkDefinition chunk{.id = Assets::AssetChunkId::Parse("base").Value(), .assets = {texture->manifest.id}};
        const auto valid = Assets::AssetChunkPlan::Create(std::array{chunk}).Value();
        SECTION("missing lease") {
            selected.clear();
        }
        SECTION("empty lease") {
            selected.front().reset();
        }
        SECTION("duplicate lease") {
            selected.push_back(texture);
        }
        SECTION("stale generation") {
            ++project.request.sourceRevision;
            selected.front() = project.Cook();
        }
        SECTION("pack selected directly") {
            chunk.assets.push_back(texture->packs.front().id);
        }
        SECTION("unreachable texture") {
            chunk.assets.front() = Assets::AssetId::FromBytes({88});
        }
        SECTION("asset limit") {
            limits.maximumAssets = texture->packs.size();
        }
        SECTION("byte limit") {
            limits.maximumArchiveBytes = texture->manifest.envelope.size();
        }
        SECTION("cancelled") {
            project.stop.RequestCancellation();
        }
        const auto roots = Assets::AssetChunkPlan::Create(std::array{chunk}).Value();
        CHECK(Application::StageVirtualTextureArchive(project.files, published.Value(), roots, selected, limits, project.stop.Token())
                  .HasError());
        const auto current = Assets::ResolveCurrentCookGeneration(project.files, project.root.path);
        REQUIRE(current.HasValue());
        CHECK(current.Value().manifestDigest == published.Value().manifestDigest);
        CHECK(Application::StageVirtualTextureArchive(project.files, current.Value(), valid, std::array{texture}, {}).HasValue());
    }

    TEST_CASE("Valid generic build output still requires the exact texture pack closure", "[vtx][publication][archive]") {
        Project project;
        const auto texture = project.Cook();
        const auto published = project.Publish({}, texture);
        REQUIRE(published.HasValue());
        auto contents = Assets::ReadCookGenerationContents(project.files, published.Value(), project.maximumBytes).Value();
        const auto id = texture->packs.back().id;
        const auto found = std::ranges::find(contents.entries, id, &Assets::AssetCookManifestEntry::assetId);
        REQUIRE(found != contents.entries.end());
        const auto index = found - contents.entries.begin();
        SECTION("missing last pack") {
            contents.entries.erase(found);
            contents.artifacts.erase(contents.artifacts.begin() + index);
        }
        SECTION("individually valid pack from another generation") {
            ++project.request.sourceRevision;
            const auto next = project.Cook();
            REQUIRE(next->packs.back().id == id);
            REQUIRE(next->packs.back().digest != found->artifactHash);
            found->artifactHash = next->packs.back().digest;
            contents.artifacts[index] = next->packs.back().envelope;
        }
        Project other;
        const auto mixed = Support::PublishFixture(other.root.path, other.profile.target, contents.entries, contents.artifacts);
        REQUIRE(mixed.HasValue());
        REQUIRE(Assets::ReadCookGenerationContents(other.files, mixed.Value(), other.maximumBytes).HasValue());
        const Assets::AssetChunkDefinition chunk{.id = Assets::AssetChunkId::Parse("base").Value(), .assets = {texture->manifest.id}};
        const auto roots = Assets::AssetChunkPlan::Create(std::array{chunk}).Value();
        const auto rejected = Application::StageVirtualTextureArchive(other.files, mixed.Value(), roots, std::array{texture}, {});
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        CHECK(rejected.ErrorValue().message.find(id.ToString()) != std::string::npos);
    }

    TEST_CASE("Server packages use only verified ordinary fallbacks and preserve nonvisual assets", "[vtx][publication][server]") {
        Project project;
        const auto mesh = Assets::AssetId::FromBytes({8});
        const auto ordinary = Assets::AssetId::FromBytes({9});
        auto decoded = Assets::DecodeCookedArtifact(Support::MakePayload(ordinary, 16)).Value();
        decoded.type = Support::Type("core.texture");
        const auto normal = Assets::EncodeCookedArtifact(decoded).Value();
        auto entry = Support::Entry(ordinary, normal);
        entry.assetType = decoded.type;
        const std::array artifacts{Support::MakePayload(mesh, 24), normal};
        const std::array entries{Support::Entry(mesh, artifacts[0]), entry};
        const auto ordinaryOnly = Support::PublishFixture(project.root.path, project.profile.target, entries, artifacts);
        REQUIRE(ordinaryOnly.HasValue());
        const auto texture = project.Cook();
        const auto published = project.Publish({}, texture);
        REQUIRE(published.HasValue());
        const Assets::AssetChunkDefinition chunk{.id = Assets::AssetChunkId::Parse("server").Value(),
                                                 .kind = Assets::AssetChunkKind::DedicatedServer,
                                                 .assets = {mesh, texture->manifest.id}};
        const auto roots = Assets::AssetChunkPlan::Create(std::array{chunk}).Value();
        const std::array choices{Application::OrdinaryTextureFallback{texture->manifest.id, ordinary, entry.artifactHash}};
        const auto stage = [&](const Assets::AssetCookGeneration &generation) {
            return Application::StageNonVisualArchive(project.files, generation, roots, choices, {});
        };
        SECTION("cancellation during manifest inspection stops before byte access") {
            CancellationSource stop;
            ArchiveReader reader;
            reader.cancelAtManifestInspection = &stop;
            reader.checkpoint = 0;
            const auto stopped = Application::StageNonVisualArchive(reader, published.Value(), roots, choices, {}, stop.Token());
            REQUIRE(stopped.HasError());
            CHECK(stopped.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
            CHECK(reader.reads == 0);
            REQUIRE(stage(published.Value()).HasValue());
        }
        SECTION("cancelling a server inventory stops subsequent reads and preserves the published generation") {
            ArchiveReader reader;
            reader.checkpoint = GENERATE(1U, 3U);
            REQUIRE(published.Value().artifactCount >= reader.checkpoint);
            CancellationSource stop;
            auto caller = stop.Token();
            reader.onRead = [&] {
                stop.RequestCancellation();
                caller = {};
            };
            const auto stopped = Application::StageNonVisualArchive(reader, published.Value(), roots, choices, {}, caller);
            REQUIRE(stopped.HasError());
            CHECK(stopped.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
            CHECK(reader.reads == reader.checkpoint);
            const auto current = Assets::ResolveCurrentCookGeneration(project.files, project.root.path);
            REQUIRE(current.HasValue());
            CHECK(current.Value().manifestDigest == published.Value().manifestDigest);
            REQUIRE(stage(current.Value()).HasValue());
        }
        const auto first = stage(ordinaryOnly.Value());
        REQUIRE(first.HasValue());
        const auto second = stage(published.Value());
        REQUIRE(second.HasValue());
        CHECK(first.Value().bytes == second.Value().bytes);
        const auto archive = Assets::AssetArchiveProvider::Open(second.Value().bytes, project.profile.target);
        REQUIRE(archive.HasValue());
        CHECK(archive.Value().Load(mesh, {}).Value() == artifacts.front());
        CHECK(archive.Value().Load(ordinary, {}).Value() == normal);
        CHECK_FALSE(archive.Value().Exists(texture->manifest.id, {}).Value());
        for (const auto &pack : texture->packs)
            CHECK_FALSE(archive.Value().Exists(pack.id, {}).Value());
        CHECK(Application::StageVirtualTextureArchive(project.files, published.Value(), roots, std::array{texture}, {}).HasError());
        SECTION("nonvisual products identify the exact virtual root still requiring an ordinary fallback") {
            auto selected = chunk;
            selected.kind = GENERATE(Assets::AssetChunkKind::Base, Assets::AssetChunkKind::DedicatedServer);
            const auto omitted = Assets::AssetId::FromBytes({4});
            const bool hasChoice = GENERATE(false, true);
            if (hasChoice)
                selected.assets.push_back(omitted);
            const auto plan = Assets::AssetChunkPlan::Create(std::array{selected}).Value();
            const std::array alternatives{choices.front(), Application::OrdinaryTextureFallback{omitted, ordinary, entry.artifactHash}};
            const auto required = std::span{alternatives}.first(hasChoice ? 2 : 1);
            const auto denied = Application::StageNonVisualArchive(project.files, published.Value(), plan, required.subspan(1), {});
            REQUIRE(denied.HasError());
            CHECK(denied.ErrorValue().code.Value() == ImportErrors::Unsupported.code.Value());
            CHECK(denied.ErrorValue().message.find(texture->manifest.id.ToString()) != std::string::npos);
            CHECK(denied.ErrorValue().message.find("fallback") != std::string::npos);
            if (!hasChoice) {
                const auto client = Application::StageVirtualTextureArchive(project.files, published.Value(), plan, {}, {});
                REQUIRE(client.HasError());
                CHECK(client.ErrorValue().code.Value() == ImportErrors::InvalidSource.code.Value());
            }
            const auto retry = Application::StageNonVisualArchive(project.files, published.Value(), plan, required, {});
            REQUIRE(retry.HasValue());
            const auto recovered = Assets::AssetArchiveProvider::Open(retry.Value().bytes, project.profile.target);
            REQUIRE(recovered.HasValue());
            CHECK(recovered.Value().Load(ordinary, {}).Value() == normal);
            CHECK_FALSE(recovered.Value().Exists(texture->manifest.id, {}).Value());
        }
        SECTION("invalid fallback declarations") {
            auto invalid = choices.front();
            SECTION("missing alternative") {
                invalid.alternative = Assets::AssetId::FromBytes({22});
            }
            SECTION("superseded digest") {
                invalid.digest.bytes[0] ^= 1;
            }
            SECTION("unrelated type") {
                invalid.alternative = mesh;
                invalid.digest = entries.front().artifactHash;
            }
            SECTION("pack as an alternative") {
                invalid.alternative = texture->packs.front().id;
                invalid.digest = texture->packs.front().digest;
            }
            SECTION("unreachable choice") {
                invalid.texture = Assets::AssetId::FromBytes({44});
            }
            SECTION("no content evidence") {
                invalid.digest = {};
            }
            CHECK(Application::StageNonVisualArchive(project.files, published.Value(), roots, std::array{invalid}, {}).HasError());
            CHECK(Application::StageNonVisualArchive(project.files, published.Value(), roots, std::array{choices.front(), choices.front()},
                                                     {})
                      .HasError());
        }
    }

    TEST_CASE("Server fallback resolution uses the complete inventory before consuming shared members", "[vtx][server][fallback]") {
        Project project;
        const auto first = project.request.asset;
        const auto second = Assets::AssetId::FromBytes({4});
        const auto ordinary = Assets::AssetId::FromBytes({8});
        const auto other = Assets::AssetId::FromBytes({9});
        const auto encode = [](const Assets::AssetId id) {
            auto decoded = Assets::DecodeCookedArtifact(Support::MakePayload(id, 16)).Value();
            decoded.type = Support::Type("core.texture");
            return Assets::EncodeCookedArtifact(decoded).Value();
        };
        const std::array artifacts{encode(ordinary), encode(other)};
        std::array entries{Support::Entry(ordinary, artifacts[0]), Support::Entry(other, artifacts[1])};
        for (auto &entry : entries)
            entry.assetType = Support::Type("core.texture");
        const auto generation = Support::PublishFixture(project.root.path, project.profile.target, entries, artifacts).Value();
        Assets::AssetChunkDefinition chunk{.id = Assets::AssetChunkId::Parse("server").Value(),
                                           .kind = Assets::AssetChunkKind::DedicatedServer,
                                           .assets = {first, second}};
        std::array choices{Application::OrdinaryTextureFallback{first, ordinary, entries.front().artifactHash},
                           Application::OrdinaryTextureFallback{second, ordinary, entries.front().artifactHash}};
        const auto stage = [&] {
            const auto roots = Assets::AssetChunkPlan::Create(std::array{chunk}).Value();
            return Application::StageNonVisualArchive(project.files, generation, roots, choices, {});
        };
        SECTION("ordinary alternatives cannot masquerade as absent virtual slots after consumption") {
            chunk.assets.back() = ordinary;
            choices.back() = {ordinary, other, entries.back().artifactHash};
            const auto rejected = stage();
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == ImportErrors::InvalidSource.code.Value());
            chunk.assets.back() = second;
            choices.back() = {second, ordinary, entries.front().artifactHash};
        }
        SECTION("every consumer must pin the correct digest") {
            choices.back().digest.bytes[0] ^= 1;
            CHECK(stage().HasError());
            choices.back().digest = entries.front().artifactHash;
        }
        SECTION("separate release roles cannot own the same member") {
            auto split = chunk;
            split.id = Assets::AssetChunkId::Parse("extra").Value();
            split.kind = Assets::AssetChunkKind::Optional;
            split.assets = {second};
            chunk.assets = {first};
            const auto roots = Assets::AssetChunkPlan::Create(std::array{chunk, split}).Value();
            CHECK(Application::StageNonVisualArchive(project.files, generation, roots, choices, {}).HasError());
            chunk.assets.push_back(second);
        }
        SECTION("also selected directly") {
            chunk.assets.push_back(ordinary);
        }
        SECTION("two slots") {}
        const auto result = stage();
        REQUIRE(result.HasValue());
        const auto archive = Assets::AssetArchiveProvider::Open(result.Value().bytes, project.profile.target).Value();
        CHECK(archive.Load(ordinary, {}).Value() == artifacts.front());
        CHECK_FALSE(archive.Exists(first, {}).Value());
        CHECK_FALSE(archive.Exists(second, {}).Value());
        CHECK_FALSE(archive.Exists(other, {}).Value());
        std::ranges::reverse(choices);
        CHECK(stage().Value().bytes == result.Value().bytes);
    }

    TEST_CASE("Incremental packaging isolates unchanged textures and rejects mixed-generation reachability",
              "[vtx][publication][archive][qualification]") {
        Project project;
        const auto first = project.Cook();
        REQUIRE(project.Publish({}, first).HasValue());
        project.request.asset = Assets::AssetId::FromBytes({5});
        const auto second = project.Cook();
        const auto initial = project.Publish({}, second);
        REQUIRE(initial.HasValue());
        const Assets::AssetChunkDefinition chunk{.id = Assets::AssetChunkId::Parse("base").Value(),
                                                 .assets = {second->manifest.id, first->manifest.id}};
        const auto roots = Assets::AssetChunkPlan::Create(std::array{chunk}).Value();
        const auto stage = [&](const Assets::AssetCookGeneration &generation, const auto &leases) {
            return Application::StageVirtualTextureArchive(project.files, generation, roots, leases,
                                                           {.maximumAssets = generation.artifactCount});
        };
        const auto previous = stage(initial.Value(), std::array{first, second});
        REQUIRE(previous.HasValue());
        auto retained = Assets::AssetArchiveProvider::Open(previous.Value().bytes, project.profile.target);
        REQUIRE(retained.HasValue());
        project.options.previous = second;
        project.options.pagesPerPack = 3;
        ++project.request.sourceRevision;
        project.pixels[64] = std::byte{19};
        const auto changed = project.Cook();
        const auto next = project.Publish(second, changed);
        REQUIRE(next.HasValue());
        REQUIRE(next.Value().artifactCount == 6);
        REQUIRE(stage(next.Value(), std::array{first, second}).HasError());
        REQUIRE(stage(initial.Value(), std::array{first, changed}).HasError());
        const auto refreshed = stage(next.Value(), std::array{changed, first});
        REQUIRE(refreshed.HasValue());
        CHECK(refreshed.Value().bytes == stage(next.Value(), std::array{first, changed}).Value().bytes);
        auto current = Assets::AssetArchiveProvider::Open(refreshed.Value().bytes, project.profile.target);
        REQUIRE(current.HasValue());
        CHECK(current.Value().Load(first->manifest.id, {}).Value() == first->manifest.envelope);
        for (const auto &pack : first->packs)
            CHECK(current.Value().Load(pack.id, {}).Value() == retained.Value().Load(pack.id, {}).Value());
        CHECK_FALSE(current.Value().Exists(second->packs.back().id, {}).Value());
        CHECK(retained.Value().Load(second->packs.back().id, {}).Value() == second->packs.back().envelope);
        const auto open = [&](const Assets::IAssetProvider &provider, const PageGeneration &texture) {
            const PageOpenRequest request{texture.manifest.id, texture.manifest.digest, project.options.dependencyFingerprint,
                                          project.profile,     project.options.limits,  project.options.maximumArtifactBytes};
            return PageProvider::Open(provider, request, {1, 4096, 65536});
        };
        const auto oldPages = open(retained.Value(), *second);
        const auto newPages = open(current.Value(), *changed);
        REQUIRE(oldPages.HasValue());
        REQUIRE(newPages.HasValue());
        CHECK(open(current.Value(), *second).HasError());
        const PageReadRequest read{oldPages.Value()->Identity(), {0, 1, 0}, 1, 4096};
        CHECK(newPages.Value()->BeginRead(read).HasError());
        CHECK(oldPages.Value()->BeginRead(read).Value().Complete().Value().bytes.front() == std::byte{1});
        auto updated = read;
        updated.generation = newPages.Value()->Identity();
        CHECK(newPages.Value()->BeginRead(updated).Value().Complete().Value().bytes.front() == std::byte{19});
    }
}  // namespace Horo::VirtualTexture
