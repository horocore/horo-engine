#include "Horo/Assets/AssetArchive.h"
#include "Horo/VirtualTexture/PageProvider.h"
#include "Horo/VirtualTexture/PageProviderSlot.h"
#include "PageProviderFixture.h"

#include <array>
#include <barrier>
#include <catch2/catch_test_macros.hpp>
#include <new>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>

namespace Horo::VirtualTexture {
    using Tests::ProviderFixture;

    TEST_CASE("An unconfigured texture profile fails before any publication access or replacement reservation",
              "[vtx][qualification][admission]") {
        struct EmptyPublication final : Assets::IAssetProvider {
            mutable unsigned accesses{};

            Result<bool> Exists(Assets::AssetId, const CancellationToken &) const override {
                ++accesses;
                return Result<bool>::Success(false);
            }

            Result<std::vector<std::uint8_t>> Load(Assets::AssetId, const CancellationToken &) const override {
                ++accesses;
                return Result<std::vector<std::uint8_t>>::Failure(MakeError(PageReadErrors::Missing));
            }
        } empty;

        ProviderFixture fixture;
        auto request = fixture.Selection();
        auto limits = fixture.limits;
        const ErrorCodeDescriptor *expected = &ImportErrors::Unsupported;
        SECTION("no target") {
            request.profile.target = {};
        }
        SECTION("no revision") {
            request.profile.revision = 0;
        }
        SECTION("missing dimension") {
            request.profile.maxDimension = 0;
        }
        SECTION("missing source budget") {
            request.profile.maxSourceBytes = 0;
        }
        SECTION("missing page budget") {
            request.profile.maxPages = 0;
        }
        SECTION("undefined target format policy") {
            request.profile.formats = static_cast<PageFormats>(255);
        }
        SECTION("the only admitted layout cannot fit one source texel") {
            request.profile.formats = PageFormats::Rgba8Only;
            request.profile.maxSourceBytes = 3;
            limits.maximumPageBytes = 64 * 64 * 4;
            expected = &ImportErrors::Capacity;
        }
        SECTION("the only admitted layout cannot fit its smallest decoded page") {
            request.profile.formats = PageFormats::Rgba8Only;
            limits.maximumPageBytes = 64 * 64 * 4 - 1;
            expected = &ImportErrors::Capacity;
        }
        SECTION("no pack capacity") {
            request.limits.maximumAssets = 1;
            expected = &ImportErrors::Capacity;
        }
        SECTION("no envelope capacity") {
            request.limits.maximumArtifactBytes = 0;
            expected = &ImportErrors::Capacity;
        }
        SECTION("no generation capacity") {
            request.maximumGenerationBytes = 0;
            expected = &ImportErrors::Capacity;
        }
        SECTION("positive envelope budget cannot fit the manifest header") {
            request.limits.maximumArtifactBytes = 1;
            expected = &ImportErrors::Capacity;
        }
        SECTION("positive generation budget cannot fit the mandatory inventory") {
            request.maximumGenerationBytes = 1;
            expected = &ImportErrors::Capacity;
        }
        const auto opened = PageProvider::Open(empty, request, limits);
        REQUIRE(opened.HasError());
        CHECK(opened.ErrorValue().code.Value() == expected->code.Value());
        CHECK(empty.accesses == 0);
        PageProviderSlot slot{request.asset, limits, 65536};
        const auto update = slot.Begin(request);
        REQUIRE(update.HasError());
        CHECK(update.ErrorValue().code.Value() == expected->code.Value());
        CHECK_FALSE(slot.Current());
        CHECK(slot.Begin(fixture.Selection()).HasValue());
        slot.Shutdown();
        CHECK(slot.Drained());
    }

    TEST_CASE("Provider overlap rejects an impossible replacement before reserving a worker", "[vtx][qualification][admission]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider source;
        fixture.Publish(source);
        const auto request = fixture.Selection();
        PageProviderSlot slot{request.asset, fixture.limits, request.maximumGenerationBytes + 1};
        auto first = slot.Begin(request).Value();
        REQUIRE(first.Prepare(source).HasValue());
        const auto installed = slot.Commit(std::move(first), request);
        REQUIRE(installed.HasValue());
        const auto rejected = slot.Begin(request);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Capacity.code.Value());
        CHECK(slot.Current()->Identity() == installed.Value());
        CHECK(slot.Current()->Load(request.asset, {}).HasValue());
        slot.Shutdown();
        CHECK(slot.Drained());
    }

    TEST_CASE("Texture budget preflight distinguishes an impossible selection from an occupied update slot",
              "[vtx][qualification][admission]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider source;
        fixture.Publish(source);
        const auto request = fixture.Selection();
        PageProviderSlot slot{request.asset, fixture.limits, request.maximumGenerationBytes};
        auto pending = slot.Begin(request).Value();
        REQUIRE(pending.Prepare(source).HasValue());

        auto impossible = request;
        SECTION("decoded page exceeds the granted bytes") {
            impossible.profile.formats = PageFormats::Rgba8Only;
        }
        SECTION("inventory has room for only the root") {
            impossible.limits.maximumAssets = 1;
        }
        const auto rejected = slot.Begin(impossible);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Capacity.code.Value());
        const auto retry = slot.Begin(request);
        REQUIRE(retry.HasError());
        CHECK(retry.ErrorValue().code.Value() == PageReadErrors::Busy.code.Value());

        const auto installed = slot.Commit(std::move(pending), request);
        REQUIRE(installed.HasValue());
        fixture.request.generation = installed.Value();
        const auto page = slot.Current()->BeginRead(fixture.request).Value().Complete();
        REQUIRE(page.HasValue());
        CHECK(page.Value().bytes.front() == std::byte{127});
        slot.Shutdown();
        CHECK(slot.Drained());
    }

    TEST_CASE("Read pressure counts shared provider denials once per opening", "[vtx][provider][pressure]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        const auto initial = provider->ReadPressure().value();
        CHECK(initial.retainedEnvelopeBytes == fixture.Selection().maximumGenerationBytes);
        CHECK(initial.maximumOutstanding == 1);
        CHECK(initial.outstanding == 0);
        {
            auto held = provider->BeginRead(fixture.request).Value();
            CHECK(provider->ValidateRead(fixture.request).HasValue());
            CHECK(provider->BeginRead(fixture.request).HasError());
            CHECK(provider->Load(fixture.source.asset, {}).HasError());
            const auto full = provider->ReadPressure().value();
            CHECK(full.outstanding == 1);
            CHECK(full.busyRejections == 2);
            CHECK(initial.busyRejections == 0);
        }
        CHECK(provider->ReadPressure().value().outstanding == 0);
        CHECK(provider->Load(fixture.source.asset, {}).HasValue());
        CHECK(provider->ReadPressure().value().busyRejections == 2);
        provider->Shutdown();
        CHECK_FALSE(provider->ReadPressure());
        CHECK(fixture.Create()->ReadPressure().value().busyRejections == 0);
    }

    TEST_CASE("An owned page read decodes the exact range and echoes the worker identity", "[vtx][provider]") {
        ProviderFixture fixture;
        auto provider = fixture.Create();
        auto handle = provider->BeginRead(fixture.request).Value();
        const auto page = handle.Complete();
        REQUIRE(page.HasValue());
        CHECK(page.Value().Request().generation.Manifest() == fixture.generation->manifest.digest);
        CHECK(page.Value().Request().operation == 17);
        CHECK(page.Value().Request().page == fixture.request.page);
        CHECK(handle.Complete().HasError());
        provider->Shutdown();
        provider->Shutdown();
        REQUIRE(page.Value().bytes.size() == 4096);
        CHECK(page.Value().bytes.front() == std::byte{127});
        CHECK(page.Value().bytes.back() == std::byte{127});
    }

    TEST_CASE("Page and Assets reads share admission without exposing a mutable pack", "[vtx][provider]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        const Assets::IAssetProvider &assets = *provider;
        const auto &pack = fixture.generation->packs.front();
        REQUIRE(assets.Exists(pack.id, {}).Value());
        REQUIRE(assets.Exists(fixture.source.asset, {}).Value());
        CHECK_FALSE(assets.Exists(Assets::AssetId::FromBytes({8}), {}).Value());
        {
            auto pending = provider->BeginRead(fixture.request);
            REQUIRE(pending.HasValue());
            const auto full = provider->BeginRead(fixture.request);
            REQUIRE(full.HasError());
            CHECK(full.ErrorValue().code.Value() == PageReadErrors::Busy.code.Value());
            CHECK(assets.Load(pack.id, {}).HasError());
        }
        auto bytes = assets.Load(pack.id, {}).Value();
        CHECK(bytes == pack.envelope);
        bytes.back() ^= 1;
        CHECK(assets.Load(pack.id, {}).Value() == pack.envelope);
        CHECK(assets.Load(fixture.source.asset, {}).Value() == fixture.generation->manifest.envelope);
        fixture.limits.maximumAssetBytes = pack.envelope.size() - 1;
        const auto restricted = fixture.Create();
        CHECK(restricted->Load(pack.id, {}).HasError());
        CHECK(restricted->BeginRead(fixture.request).Value().Complete().HasValue());
    }

    TEST_CASE("Virtual page read rejects stale or invalid evidence before reserving", "[vtx][provider]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        auto request = fixture.request;
        SECTION("other generation") {
            request.generation = {};
        }
        SECTION("zero operation") {
            request.operation = 0;
        }
        SECTION("no such column") {
            ++request.page.x;
        }
        SECTION("no such level") {
            request.page.mip = 8;
        }
        SECTION("result one byte too large") {
            --request.maximumResultBytes;
        }
        REQUIRE(provider->BeginRead(request).HasError());
        CHECK(provider->BeginRead(fixture.request).HasValue());
    }

    TEST_CASE("Late cancellation releases page admission while terminal handles remain observable", "[vtx][provider]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        CancellationSource stop;
        auto pending = provider->BeginRead(fixture.request, stop.Token()).Value();
        stop.RequestCancellation();
        auto completion = pending.Complete();
        REQUIRE(completion.HasError());
        CHECK(completion.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        CHECK(provider->BeginRead(fixture.request, stop.Token()).HasError());
        CHECK(provider->BeginRead(fixture.request).Value().Complete().HasValue());
    }

    TEST_CASE("Queued page reads retain the generation only through retirement", "[vtx][provider]") {
        ProviderFixture fixture;
        auto provider = fixture.Create();
        std::weak_ptr<const PageGeneration> old = fixture.generation;
        auto pending = provider->BeginRead(fixture.request).Value();
        fixture.pixels.back() = std::byte{23};
        fixture.generation = CookPageGeneration(fixture.source, 3, fixture.profile, fixture.options, fixture.cache).Value();
        const auto originalRequest = fixture.request;
        auto replacement = fixture.Create();
        CHECK(replacement->BeginRead(originalRequest).HasError());
        provider->Shutdown();
        CHECK_FALSE(old.expired());
        CHECK(provider->BeginRead(fixture.request).HasError());
        provider.reset();
        REQUIRE(pending.Complete().HasError());
        CHECK(old.expired());
        CHECK(replacement->BeginRead(fixture.request).Value().Complete().Value().bytes.front() == std::byte{23});
    }

    TEST_CASE("Provider creation and terminal asset requests fail without exposing artifacts", "[vtx][provider]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider published;
        CHECK(PageProvider::Create(published, {}, fixture.limits).HasError());
        CHECK(PageProvider::Create(published, fixture.generation, {0, 4096, 65536}).HasError());
        CHECK(PageProvider::Create(published, fixture.generation, {1, 4095, 65536}).HasError());
        CHECK(PageProvider::Create(published, fixture.generation, {1, 4096, 0}).HasError());
        const auto provider = fixture.Create();
        CHECK(provider->Load(Assets::AssetId::FromBytes({8}), {}).HasError());
        CancellationSource stop;
        stop.RequestCancellation();
        CHECK(provider->Load(fixture.source.asset, stop.Token()).HasError());
        CHECK(provider->Exists(fixture.source.asset, stop.Token()).HasError());
        provider->Shutdown();
        CHECK(provider->Load(fixture.source.asset, {}).HasError());
        CHECK(provider->Exists(fixture.source.asset, {}).HasError());
    }

    TEST_CASE("Cold and warm admission preserve publication failures and late cancellation", "[vtx][provider][publication-error]") {
        ProviderFixture fixture;

        struct FailingPublication final : Assets::IAssetProvider {
            Assets::MemoryAssetProvider source;
            mutable CancellationSource stop;
            bool cancel{};
            bool failAllocation{};
            bool throwFailure{};

            Result<bool> Exists(Assets::AssetId id, const CancellationToken &token) const override {
                return source.Exists(id, token);
            }

            Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &token) const override {
                auto loaded = source.Load(id, token);
                if (loaded.HasValue())
                    return loaded;
                if (cancel)
                    stop.RequestCancellation();
                if (failAllocation)
                    throw std::bad_alloc{};
                if (throwFailure)
                    throw std::runtime_error("private provider location");
                return loaded;
            }
        } publication;

        fixture.Publish(publication.source);
        const auto missing = fixture.generation->packs.back().id;
        publication.source.Remove(missing);
        const auto cause = publication.source.Load(missing, {}).ErrorValue();
        const auto open = [&](bool cold) {
            return cold ? PageProvider::Open(publication, fixture.Selection(), fixture.limits, publication.stop.Token())
                        : PageProvider::Create(publication, fixture.generation, fixture.limits, publication.stop.Token());
        };
        bool cold{};
        SECTION("cold open") {
            cold = true;
        }
        SECTION("warm comparison") {
            cold = false;
        }
        const auto unavailable = open(cold);
        REQUIRE(unavailable.HasError());
        CHECK(unavailable.ErrorValue().code.Value() == PageReadErrors::Unavailable.code.Value());
        CHECK(ErrorChainContains(unavailable.ErrorValue(), cause.domain, cause.code));
        publication.failAllocation = true;
        const auto allocation = open(cold);
        REQUIRE(allocation.HasError());
        CHECK(allocation.ErrorValue().code.Value() == ImportErrors::Capacity.code.Value());
        publication.failAllocation = false;
        publication.throwFailure = true;
        const auto failed = open(cold);
        REQUIRE(failed.HasError());
        CHECK(failed.ErrorValue().code.Value() == PageReadErrors::Unavailable.code.Value());
        CHECK(failed.ErrorValue().message == PageReadErrors::Unavailable.summary);
        publication.throwFailure = false;
        publication.cancel = true;
        const auto cancelled = open(cold);
        REQUIRE(cancelled.HasError());
        CHECK(cancelled.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        CHECK(ErrorChainContains(cancelled.ErrorValue(), cause.domain, cause.code));
    }

    TEST_CASE("An unselected texture cannot open a provider or expose unrelated Assets", "[vtx][qualification]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider selected;
        const auto open = [&](CancellationToken token = {}) {
            return PageProvider::Create(selected, fixture.generation, fixture.limits, token);
        };
        CHECK(open().HasError());
        const auto &root = fixture.generation->manifest;
        selected.Insert(root.id, root.envelope);
        CHECK(open().HasError());
        for (const auto &pack : fixture.generation->packs)
            selected.Insert(pack.id, pack.envelope);
        const auto &last = fixture.generation->packs.back();
        auto damaged = last.envelope;
        damaged.back() ^= 1;
        selected.Insert(last.id, std::move(damaged));
        const auto rejected = open();
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        selected.Insert(last.id, last.envelope);
        CancellationSource stop;
        stop.RequestCancellation();
        CHECK(open(stop.Token()).HasError());
        const auto unrelated = Assets::AssetId::FromBytes({8});
        selected.Insert(unrelated, {1});
        const auto admitted = open();
        REQUIRE(admitted.HasValue());
        CHECK_FALSE(admitted.Value()->Exists(unrelated, {}).Value());
        CHECK(admitted.Value()->Load(unrelated, {}).HasError());
        selected.Remove(last.id);
        CHECK(open().HasError());
        CHECK(admitted.Value()->Load(last.id, {}).Value() == last.envelope);
    }

    TEST_CASE("Moving a pending page read releases only the replaced reservation", "[vtx][provider]") {
        ProviderFixture fixture;
        fixture.limits.maximumOutstanding = 2;
        const auto provider = fixture.Create();
        auto first = provider->BeginRead(fixture.request).Value();
        ++fixture.request.operation;
        auto second = provider->BeginRead(fixture.request).Value();
        first = std::move(second);
        CHECK(second.Complete().HasError());
        auto third = provider->BeginRead(fixture.request);
        REQUIRE(third.HasValue());
        CHECK(provider->BeginRead(fixture.request).HasError());
        CHECK(first.Complete().Value().Request().operation == fixture.request.operation);
        CHECK(provider->BeginRead(fixture.request).HasValue());
    }

    TEST_CASE("Concurrent virtual texture reads cannot oversubscribe the provider", "[vtx][provider]") {
        ProviderFixture fixture;
        fixture.limits.maximumOutstanding = 2;
        const auto provider = fixture.Create();
        constexpr std::size_t workers = 8;
        std::barrier start{workers};
        std::barrier reserved{workers};
        std::atomic<unsigned> admitted{};
        std::atomic<unsigned> completed{};
        {
            std::array<std::jthread, workers> threads;
            for (std::size_t i = 0; i < workers; ++i) {
                threads[i] = std::jthread([&, i] {
                    auto request = fixture.request;
                    request.operation += i;
                    start.arrive_and_wait();
                    auto read = provider->BeginRead(request);
                    if (read.HasValue())
                        ++admitted;
                    reserved.arrive_and_wait();
                    if (read.HasValue() && std::move(read).Value().Complete().HasValue())
                        ++completed;
                });
            }
        }
        CHECK(admitted.load() == 2);
        CHECK(completed.load() == 2);
        CHECK(provider->BeginRead(fixture.request).HasValue());
    }

    TEST_CASE("An archived texture opens after cook and archive owners retire", "[vtx][provider][archive]") {
        std::shared_ptr<PageProvider> provider;
        PageReadRequest read;
        {
            ProviderFixture fixture;
            SECTION("raw") {
                fixture.source.settings.compression = Compression::Raw;
                fixture.generation = CookPageGeneration(fixture.source, 3, fixture.profile, fixture.options, fixture.cache).Value();
            }
            SECTION("lossless") {}
            auto selection = fixture.Selection();
            read = fixture.request;
            std::vector<Assets::AssetArchiveInput> artifacts{{selection.asset, fixture.generation->manifest.envelope}};
            Assets::AssetChunkDefinition chunk{.id = Assets::AssetChunkId::Parse("texture").Value(), .assets = {selection.asset}};
            for (const auto &pack : fixture.generation->packs) {
                artifacts.push_back({pack.id, pack.envelope});
                chunk.assets.push_back(pack.id);
            }
            const auto plan = Assets::AssetChunkPlan::Create(std::array{chunk});
            REQUIRE(plan.HasValue());
            const auto archive = Assets::BuildAssetArchive(plan.Value(), fixture.profile.target, artifacts);
            REQUIRE(archive.HasValue());
            const auto published = Assets::AssetArchiveProvider::Open(archive.Value(), fixture.profile.target);
            REQUIRE(published.HasValue());
            fixture.generation.reset();
            fixture.pixels.fill(std::byte{0});
            auto opened = PageProvider::Open(published.Value(), selection, fixture.limits);
            REQUIRE(opened.HasValue());
            provider = std::move(opened).Value();
            read.generation = provider->Identity();
            for (const auto &artifact : artifacts)
                CHECK(provider->Load(artifact.id, {}).Value() == artifact.bytes);
        }
        auto handle = provider->BeginRead(read);
        REQUIRE(handle.HasValue());
        const auto result = std::move(handle).Value().Complete();
        REQUIRE(result.HasValue());
        CHECK(result.Value().bytes == std::vector<std::byte>(4096, std::byte{127}));
        read.page = {7, 0, 0};
        REQUIRE(provider->BeginRead(read).Value().Complete().HasValue());
    }

    TEST_CASE("Cold open retains the verified texture identity when the host reselects during root load", "[vtx][provider][open]") {
        struct Publication final : Assets::IAssetProvider {
            Assets::MemoryAssetProvider source;
            mutable PageOpenRequest selection;
            Sha256Digest replacement;

            Result<bool> Exists(Assets::AssetId id, const CancellationToken &stop) const override {
                return source.Exists(id, stop);
            }

            Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &stop) const override {
                auto bytes = source.Load(id, stop);
                if (id == selection.asset)
                    selection.generation = replacement;
                return bytes;
            }
        } publication;

        ProviderFixture fixture;
        fixture.Publish(publication.source);
        publication.selection = fixture.Selection();
        ++fixture.source.sourceRevision;
        const auto next =
            CookPageGeneration(fixture.source, fixture.source.sourceRevision, fixture.profile, fixture.options, fixture.cache);
        REQUIRE(next.HasValue());
        publication.replacement = next.Value()->manifest.digest;
        REQUIRE(publication.replacement != fixture.generation->manifest.digest);

        const auto opened = PageProvider::Open(publication, publication.selection, fixture.limits);
        REQUIRE(opened.HasValue());
        CHECK(publication.selection.generation == publication.replacement);
        CHECK(opened.Value()->Identity().Manifest() == fixture.generation->manifest.digest);
        CHECK(opened.Value()->Load(fixture.source.asset, {}).Value() == fixture.generation->manifest.envelope);
        const auto retry = PageProvider::Open(publication.source, publication.selection, fixture.limits);
        REQUIRE(retry.HasError());
        CHECK(retry.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
    }

    TEST_CASE("Opening a texture requires a current selection and exact capacity", "[vtx][provider][open]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider published;
        fixture.Publish(published);
        auto request = fixture.Selection();
        auto &limits = fixture.limits;
        REQUIRE(PageProvider::Open(published, request, limits).HasValue());
        SECTION("one byte over total") {
            --request.maximumGenerationBytes;
        }
        SECTION("root too large") {
            request.limits.maximumArtifactBytes = fixture.generation->manifest.envelope.size() - 1;
        }
        SECTION("missing asset slot") {
            --request.limits.maximumAssets;
        }
        SECTION("page result too large") {
            --limits.maximumPageBytes;
        }
        SECTION("different generation") {
            request.generation.bytes.back() ^= 1;
        }
        SECTION("different dependency closure") {
            request.dependencyFingerprint.bytes.front() ^= 1;
        }
        SECTION("profile replacement") {
            ++request.profile.revision;
        }
        SECTION("target no longer accepts masks") {
            request.profile.formats = PageFormats::Rgba8Only;
        }
        SECTION("same revision with a narrower but compatible layout policy") {
            request.profile.formats = PageFormats::R8Only;
        }
        SECTION("same revision with changed limits") {
            ++request.profile.maxPages;
        }
        SECTION("different target") {
            request.profile.target = AssetCookTargetId::Parse("headless-null").Value();
        }
        SECTION("missing last pack") {
            published.Remove(fixture.generation->packs.back().id);
        }
        SECTION("late replacement") {
            const auto &pack = fixture.generation->packs.back();
            auto bytes = pack.envelope;
            bytes.back() ^= 1;
            published.Insert(pack.id, std::move(bytes));
        }
        REQUIRE(PageProvider::Open(published, request, limits).HasError());
        fixture.Publish(published);
        CHECK(PageProvider::Open(published, fixture.Selection(), {1, 4096, 65536}).HasValue());
    }

    TEST_CASE("An intact outer envelope cannot admit a malformed texture manifest", "[vtx][provider][open]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider published;
        fixture.Publish(published);
        auto request = fixture.Selection();
        auto root = Assets::DecodeCookedArtifact(fixture.generation->manifest.envelope).Value();
        auto &payload = root.payload;
        constexpr std::size_t header = 152;
        constexpr std::size_t pack = 88;
        constexpr std::size_t range = 100;
        const auto first = header + pack * fixture.generation->packs.size();
        REQUIRE(payload.size() == first + range * fixture.generation->pages.size());
        SECTION("truncated prefix") {
            payload.resize(header - 1);
        }
        SECTION("trailing data") {
            payload.push_back(1);
        }
        SECTION("wrong magic") {
            payload[0] ^= 1;
        }
        SECTION("future version") {
            ++payload[8];
        }
        SECTION("semantic with valid low byte") {
            payload[29] = 1;
        }
        SECTION("unsupported codec") {
            payload[40] = 0;
        }
        SECTION("zero pack grouping") {
            payload[44] = 0;
        }
        SECTION("wrong page size") {
            ++payload[64];
        }
        SECTION("oversized pack count") {
            payload[79] = 255;
        }
        SECTION("oversized page count") {
            payload[87] = 255;
        }
        SECTION("changed recipe") {
            payload[88] ^= 1;
        }
        SECTION("unexpected pack identity") {
            payload[header] ^= 1;
        }
        SECTION("wrong pack key") {
            payload[header + 16] ^= 1;
        }
        SECTION("wrong pack digest") {
            payload[header + 48] ^= 1;
        }
        SECTION("wrong pack length") {
            ++payload[header + 80];
        }
        SECTION("duplicate page") {
            payload[first + range + 4] = 0;
        }
        SECTION("wrong ordinal") {
            ++payload[first + 12];
        }
        SECTION("gap") {
            ++payload[first + 20];
        }
        SECTION("overflowing stored range") {
            payload[first + 35] = 255;
        }
        SECTION("incorrect stored digest") {
            payload[first + 36] ^= 1;
        }
        SECTION("incorrect last decoded digest") {
            payload.back() ^= 1;
        }
        SECTION("incorrect root key") {
            root.cacheKeyDigest.bytes.front() ^= 1;
        }
        root.payloadDigest = ComputeSha256(std::as_bytes(std::span{payload}));
        auto envelope = Assets::EncodeCookedArtifact(root);
        REQUIRE(envelope.HasValue());
        REQUIRE(Assets::DecodeCookedArtifact(envelope.Value()).HasValue());
        request.generation = ComputeSha256(std::as_bytes(std::span{envelope.Value()}));
        request.maximumGenerationBytes = fixture.options.maximumArtifactBytes;
        published.Insert(request.asset, std::move(envelope).Value());
        CHECK(PageProvider::Open(published, request, fixture.limits).HasError());
    }

    TEST_CASE("Cold open rejects invalid final pack declarations before any pack I/O", "[vtx][provider][inventory]") {
        struct Counted final : Assets::IAssetProvider {
            Assets::MemoryAssetProvider published;
            mutable std::size_t reads{};

            Result<bool> Exists(Assets::AssetId id, const CancellationToken &token) const override {
                return published.Exists(id, token);
            }

            Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &token) const override {
                ++reads;
                return published.Load(id, token);
            }
        } counted;

        ProviderFixture fixture;
        fixture.Publish(counted.published);
        auto request = fixture.Selection();
        auto root = Assets::DecodeCookedArtifact(fixture.generation->manifest.envelope).Value();
        const auto &packs = fixture.generation->packs;
        REQUIRE(packs.size() > 1);
        constexpr std::size_t headerBytes = 152;
        constexpr std::size_t packBytes = 88;
        constexpr std::size_t rangeBytes = 100;
        const auto lastPack = headerBytes + packBytes * (packs.size() - 1);
        const auto lastPage = root.payload.size() - rangeBytes;
        const ErrorCodeDescriptor *expected = &PageIntegrityFailed;
        SECTION("last pack key") {
            root.payload[lastPack + 16] ^= 1;
        }
        SECTION("last coordinate") {
            root.payload[lastPage + 4] ^= 1;
        }
        SECTION("last range escapes the pack") {
            root.payload[lastPage + 35] = 255;
        }
        SECTION("aggregate payload cannot fit even without envelope overhead") {
            request.maximumGenerationBytes = fixture.generation->manifest.envelope.size() - 1;
            for (const auto &pack : packs)
                request.maximumGenerationBytes += pack.payloadBytes;
            expected = &ImportErrors::Capacity;
        }
        root.payloadDigest = ComputeSha256(std::as_bytes(std::span{root.payload}));
        auto envelope = Assets::EncodeCookedArtifact(root).Value();
        request.generation = ComputeSha256(std::as_bytes(std::span{envelope}));
        counted.published.Insert(request.asset, std::move(envelope));
        const auto rejected = PageProvider::Open(counted, request, fixture.limits);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == expected->code.Value());
        CHECK(counted.reads == 1);

        fixture.Publish(counted.published);
        REQUIRE(PageProvider::Open(counted, fixture.Selection(), fixture.limits).HasValue());
        CHECK(counted.reads == packs.size() + 2);
    }

    TEST_CASE("Cancellation after a successful pack read discards the entire cold candidate", "[vtx][provider][open]") {
        struct Delayed final : Assets::IAssetProvider {
            Assets::MemoryAssetProvider published;
            mutable CancellationSource stop;
            mutable std::size_t loads{};

            Result<bool> Exists(Assets::AssetId id, const CancellationToken &token) const override {
                return published.Exists(id, token);
            }

            Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &token) const override {
                auto bytes = published.Load(id, token);
                if (++loads == 2)
                    stop.RequestCancellation();
                return bytes;
            }
        } delayed;

        ProviderFixture fixture;
        fixture.Publish(delayed.published);
        const auto cancelled = PageProvider::Open(delayed, fixture.Selection(), fixture.limits, delayed.stop.Token());
        REQUIRE(cancelled.HasError());
        CHECK(cancelled.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        CHECK(delayed.loads == 2);
        CHECK(PageProvider::Open(delayed, fixture.Selection(), fixture.limits, delayed.stop.Token()).HasError());
        CHECK(delayed.loads == 2);
        CHECK(PageProvider::Open(delayed.published, fixture.Selection(), fixture.limits).HasValue());
    }

    TEST_CASE("A texture descriptor retains only verified metadata across cook and cold activation", "[vtx][provider][descriptor]") {
        ProviderFixture fixture;
        std::array<std::byte, 12> rgba{};
        auto &source = fixture.source;
        source.width = 3;
        source.format = PixelFormat::Rgba8;
        source.settings.semantic = Semantic::SrgbColor;
        source.settings.address = AddressMode::Repeat;
        source.settings.border = 1;
        source.pixels = rgba;
        fixture.limits.maximumPageBytes = 66 * 66 * 4;
        fixture.generation = CookPageGeneration(source, 3, fixture.profile, fixture.options, fixture.cache).Value();
        std::weak_ptr<const PageGeneration> owner = fixture.generation;
        std::shared_ptr<PageProvider> provider;
        SECTION("sealed source") {
            provider = fixture.Create();
        }
        SECTION("reopened publication") {
            Assets::MemoryAssetProvider selection;
            fixture.Publish(selection);
            auto opened = PageProvider::Open(selection, fixture.Selection(), fixture.limits);
            REQUIRE(opened.HasValue());
            provider = std::move(opened).Value();
        }
        const TextureReference slot{source.asset, Semantic::SrgbColor, AddressMode::Repeat, MipPolicy::FullChain, TextureTier::Atlas};
        const auto description = provider->Describe(slot, TextureTier::Atlas);
        REQUIRE(description.HasValue());
        const auto &descriptor = description.Value();
        CHECK(descriptor.generation.Manifest() == fixture.generation->manifest.digest);
        fixture.generation.reset();
        provider->Shutdown();
        CHECK(provider->Describe(slot, TextureTier::Atlas).HasError());
        provider.reset();
        CHECK(owner.expired());
        CHECK(descriptor.image.asset == source.asset);
        CHECK(descriptor.image.sourceRevision == 3);
        CHECK(descriptor.image.profile.target == fixture.profile.target);
        CHECK(descriptor.image.profile.revision == fixture.profile.revision);
        CHECK(descriptor.image.width == 3);
        CHECK(descriptor.image.height == 1);
        CHECK(descriptor.image.mipCount == 2);
        CHECK(descriptor.image.pageCount == 2);
        CHECK(descriptor.image.format == PixelFormat::Rgba8);
        CHECK(descriptor.image.settings.border == 1);
        CHECK(descriptor.image.settings.pageSize == 64);
        CHECK(descriptor.image.settings.semantic == Semantic::SrgbColor);
        CHECK(descriptor.image.settings.address == AddressMode::Repeat);
        CHECK(descriptor.codec == PageCodec::Deflate);
        CHECK(descriptor.pageBytes == 66 * 66 * 4);
        CHECK(descriptor.tier == TextureTier::Atlas);
        CHECK(descriptor.limits.maximumPageBytes == descriptor.pageBytes);
    }

    TEST_CASE("CPU descriptor support matrix requires an exact admitted tier and leaves pressure unchanged",
              "[vtx][provider][tier-matrix]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        for (const auto required : {TextureTier::Atlas, TextureTier::Sparse}) {
            const TextureReference slot{fixture.source.asset, Semantic::Mask, AddressMode::Clamp, MipPolicy::FullChain, required};
            for (const auto admitted : {TextureTier::Unavailable, TextureTier::Atlas, TextureTier::Sparse}) {
                CAPTURE(static_cast<unsigned>(required), static_cast<unsigned>(admitted));
                const auto descriptor = provider->Describe(slot, admitted);
                if (admitted == required) {
                    REQUIRE(descriptor.HasValue());
                    CHECK(descriptor.Value().tier == required);
                    CHECK(provider->ValidateDescriptor(descriptor.Value(), slot, admitted).HasValue());
                } else {
                    REQUIRE(descriptor.HasError());
                    CHECK(descriptor.ErrorValue().code.Value() == ImportErrors::Unsupported.code.Value());
                }
                const auto pressure = provider->ReadPressure();
                REQUIRE(pressure);
                CHECK(pressure->outstanding == 0);
            }
        }
    }

    TEST_CASE("Incompatible slots cannot authorize a provider descriptor", "[vtx][provider][descriptor]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        TextureReference slot{fixture.source.asset, Semantic::Mask, AddressMode::Clamp, MipPolicy::FullChain, TextureTier::Sparse};
        auto tier = TextureTier::Sparse;
        SECTION("unknown asset") {
            slot.asset = Assets::AssetId::FromBytes({99});
        }
        SECTION("wrong semantic") {
            slot.semantic = Semantic::LinearColor;
        }
        SECTION("different addressing") {
            slot.address = AddressMode::Repeat;
        }
        SECTION("different mips") {
            slot.mips = MipPolicy::BaseOnly;
        }
        SECTION("unavailable") {
            tier = TextureTier::Unavailable;
        }
        SECTION("unqualified sparse binding") {
            tier = TextureTier::Atlas;
        }
        SECTION("matching unknown tier") {
            slot.required = tier = static_cast<TextureTier>(99);
        }
        REQUIRE(provider->Describe(slot, tier).HasError());
        CHECK(provider->BeginRead(fixture.request).HasValue());
    }

    TEST_CASE("A detached page keeps its admitted request across recook and move assignment", "[vtx][provider][identity]") {
        static_assert(!std::is_constructible_v<PageReadResult, PageReadRequest, std::vector<std::byte>>);
        static_assert(!std::is_assignable_v<decltype(std::declval<PageReadResult &>().Request()), PageReadRequest>);
        static_assert(std::is_move_assignable_v<PageReadResult>);

        ProviderFixture fixture;
        const auto initial = fixture.Create();
        const auto original = fixture.request;
        auto late = initial->BeginRead(original).Value().Complete().Value();

        fixture.pixels.back() = std::byte{23};
        ++fixture.source.sourceRevision;
        fixture.generation =
            CookPageGeneration(fixture.source, fixture.source.sourceRevision, fixture.profile, fixture.options, fixture.cache).Value();
        const auto replacement = fixture.Create();
        auto current = replacement->BeginRead(fixture.request).Value().Complete().Value();
        REQUIRE(replacement->Matches(fixture.request, current));
        REQUIRE(current.bytes.size() == late.bytes.size());
        REQUIRE(current.bytes != late.bytes);

        current = std::move(late);
        CHECK(current.Request() == original);
        CHECK(current.bytes.front() == std::byte{127});
        CHECK(initial->Matches(original, current));
        CHECK_FALSE(replacement->Matches(fixture.request, current));
        CHECK_FALSE(replacement->Matches(original, current));
    }

    TEST_CASE("Deferred texture bindings require the exact live descriptor and current slot", "[vtx][provider][descriptor]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        const TextureReference slot{fixture.source.asset, Semantic::Mask, AddressMode::Clamp, MipPolicy::FullChain, TextureTier::Atlas};
        const auto prepared = provider->Describe(slot, slot.required);
        REQUIRE(prepared.HasValue());
        const auto &descriptor = prepared.Value();
        REQUIRE(provider->ValidateDescriptor(descriptor, slot, slot.required).HasValue());

        SECTION("the slot and admitted tier both changed") {
            auto current = slot;
            current.required = TextureTier::Sparse;
            REQUIRE(provider->Describe(current, current.required).HasValue());
            const auto rejected = provider->ValidateDescriptor(descriptor, current, current.required);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        }
        SECTION("the current slot requires different sampling") {
            auto current = slot;
            current.address = AddressMode::Repeat;
            const auto rejected = provider->ValidateDescriptor(descriptor, current, current.required);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Unsupported.code.Value());
        }
        SECTION("opening identity and current sampling take precedence over detached metadata") {
            auto changed = descriptor;
            ++changed.pageBytes;
            auto current = slot;
            current.address = AddressMode::Repeat;
            const auto unsupported = provider->ValidateDescriptor(changed, current, current.required);
            REQUIRE(unsupported.HasError());
            CHECK(unsupported.ErrorValue().code.Value() == ImportErrors::Unsupported.code.Value());

            const auto replacement = fixture.Create();
            const auto stale = replacement->ValidateDescriptor(changed, current, current.required);
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
            replacement->Shutdown();
            const auto closed = replacement->ValidateDescriptor(changed, current, current.required);
            REQUIRE(closed.HasError());
            CHECK(closed.ErrorValue().code.Value() == PageReadErrors::Closed.code.Value());
        }
        SECTION("identical bytes were reopened") {
            const auto replacement = fixture.Create();
            const auto rejected = replacement->ValidateDescriptor(descriptor, slot, slot.required);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        }
        SECTION("detached metadata was changed without changing generation") {
            auto changed = descriptor;
            SECTION("border") {
                ++changed.image.settings.border;
            }
            SECTION("target budget") {
                ++changed.image.profile.maxPages;
            }
            SECTION("page geometry") {
                ++changed.image.pageCount;
            }
            SECTION("decoded size") {
                ++changed.pageBytes;
            }
            SECTION("codec") {
                changed.codec = PageCodec::Raw;
            }
            SECTION("provider limits") {
                ++changed.limits.maximumOutstanding;
            }
            const auto rejected = provider->ValidateDescriptor(changed, slot, slot.required);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        }
        CHECK(provider->ValidateDescriptor(descriptor, slot, slot.required).HasValue());
        provider->Shutdown();
        const auto closed = provider->ValidateDescriptor(descriptor, slot, slot.required);
        REQUIRE(closed.HasError());
        CHECK(closed.ErrorValue().code.Value() == PageReadErrors::Closed.code.Value());
    }

    TEST_CASE("An identical publication reopened twice never accepts the earlier read identity", "[vtx][provider][identity]") {
        ProviderFixture fixture;
        std::weak_ptr<const PageGeneration> leased = fixture.generation;
        auto initial = fixture.Create();
        const auto first = fixture.request;
        CHECK(first.generation.Asset() == fixture.source.asset);
        auto pending = initial->BeginRead(first).Value();
        const auto replacement = fixture.Create();
        CHECK(first.generation.Manifest() == replacement->Identity().Manifest());
        CHECK(first.generation != replacement->Identity());
        const auto rejected = replacement->BeginRead(first);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        const auto late = pending.Complete();
        REQUIRE(late.HasValue());
        REQUIRE(initial->Matches(first, late.Value()));
        CHECK_FALSE(replacement->Matches(first, late.Value()));
        CHECK_FALSE(replacement->Matches(fixture.request, late.Value()));
        const auto current = replacement->BeginRead(fixture.request).Value().Complete();
        REQUIRE(current.HasValue());
        CHECK(replacement->Matches(fixture.request, current.Value()));
        CHECK(current.Value().bytes == late.Value().bytes);
        initial->Shutdown();
        CHECK(initial->Identity() == PageGenerationId{});
        CHECK_FALSE(initial->Matches(first, late.Value()));
        initial.reset();
        replacement->Shutdown();
        fixture.generation.reset();
        CHECK(leased.expired());
        CHECK(first.generation != fixture.request.generation);
    }

    TEST_CASE("Provider completion matching rejects changed owner evidence and incomplete bytes", "[vtx][provider][identity]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        auto expected = fixture.request;
        auto result = provider->BeginRead(expected).Value().Complete().Value();
        REQUIRE(provider->Matches(expected, result));
        SECTION("operation replaced") {
            ++expected.operation;
        }
        SECTION("page replaced") {
            --expected.page.x;
        }
        SECTION("limit changed") {
            ++expected.maximumResultBytes;
        }
        SECTION("missing identity") {
            expected.generation = {};
        }
        SECTION("short result") {
            result.bytes.pop_back();
        }
        SECTION("oversized result") {
            result.bytes.push_back(std::byte{});
        }
        SECTION("retired") {
            provider->Shutdown();
        }
        CHECK_FALSE(provider->Matches(expected, result));
    }

    TEST_CASE("Provider replacement preserves the previous root on failed, stale and cancelled updates", "[vtx][provider][slot]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider selected;
        fixture.Publish(selected);
        const auto initial = fixture.Selection();
        PageProviderSlot slot{initial.asset, fixture.limits, 65536};
        CHECK_FALSE(slot.Current());
        auto first = slot.Begin(initial).Value();
        CHECK(slot.Begin(initial).HasError());
        REQUIRE(first.Prepare(selected).HasValue());
        CHECK(first.Prepare(selected).HasError());
        CHECK_FALSE(slot.Current());
        const auto active = slot.Commit(std::move(first), initial);
        REQUIRE(active.HasValue());
        CHECK(slot.Current()->Identity() == active.Value());
        fixture.pixels.back() = std::byte{23};
        ++fixture.source.sourceRevision;
        fixture.generation = CookPageGeneration(fixture.source, 4, fixture.profile, fixture.options, fixture.cache).Value();
        const auto next = fixture.Selection();
        CancellationSource stop;
        auto update = slot.Begin(next, stop.Token()).Value();
        SECTION("selected build is stale") {
            REQUIRE(update.Prepare(selected).HasError());
        }
        SECTION("abandon unprepared") {
            CHECK(slot.Commit(std::move(update), next).HasError());
        }
        SECTION("selection superseded after worker completion") {
            fixture.Publish(selected);
            REQUIRE(update.Prepare(selected).HasValue());
            CHECK(slot.Commit(std::move(update), initial).HasError());
        }
        SECTION("same bytes but tighter policy") {
            fixture.Publish(selected);
            REQUIRE(update.Prepare(selected).HasValue());
            auto current = next;
            --current.limits.maximumAssets;
            CHECK(slot.Commit(std::move(update), current).HasError());
        }
        SECTION("cancel after successful preparation") {
            fixture.Publish(selected);
            REQUIRE(update.Prepare(selected).HasValue());
            stop.RequestCancellation();
            const auto failed = slot.Commit(std::move(update), next);
            REQUIRE(failed.HasError());
            CHECK(failed.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        }
        SECTION("foreign owner") {
            fixture.Publish(selected);
            REQUIRE(update.Prepare(selected).HasValue());
            PageProviderSlot other{initial.asset, fixture.limits, 65536};
            CHECK(other.Commit(std::move(update), next).HasError());
            CHECK_FALSE(other.Current());
        }
        REQUIRE(slot.Current()->Identity() == active.Value());
        fixture.request.generation = active.Value();
        CHECK(slot.Current()->BeginRead(fixture.request).Value().Complete().Value().bytes.front() == std::byte{127});
        fixture.Publish(selected);
        auto retry = slot.Begin(next).Value();
        REQUIRE(retry.Prepare(selected).HasValue());
        const auto replaced = slot.Commit(std::move(retry), next);
        REQUIRE(replaced.HasValue());
        CHECK(replaced.Value() != active.Value());
        CHECK(slot.Current()->BeginRead(fixture.request).HasError());
        fixture.request.generation = replaced.Value();
        CHECK(slot.Current()->BeginRead(fixture.request).Value().Complete().Value().bytes.front() == std::byte{23});
    }

    TEST_CASE("Provider slots enforce exact overlap and drain both retiring generations", "[vtx][provider][slot]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider selected;
        fixture.Publish(selected);
        const auto request = fixture.Selection();
        const auto charge = request.maximumGenerationBytes;
        bool shortBudget{};
        SECTION("exact peak") {}
        SECTION("one byte short") {
            shortBudget = true;
        }
        PageProviderSlot slot{request.asset, fixture.limits, 2 * charge - static_cast<std::size_t>(shortBudget)};
        auto first = slot.Begin(request).Value();
        REQUIRE(first.Prepare(selected).HasValue());
        fixture.request.generation = slot.Commit(std::move(first), request).Value();
        const auto old = slot.Current();
        auto pending = old->BeginRead(fixture.request).Value();
        auto replacement = slot.Begin(request).Value();
        if (shortBudget) {
            const auto failed = replacement.Prepare(selected);
            REQUIRE(failed.HasError());
            CHECK(failed.ErrorValue().code.Value() == ImportErrors::Capacity.code.Value());
            CHECK(slot.Current() == old);
            CHECK(pending.Complete().HasValue());
            CHECK(slot.Begin(request).HasValue());
            return;
        }
        REQUIRE(replacement.Prepare(selected).HasValue());
        fixture.request.generation = slot.Commit(std::move(replacement), request).Value();
        CHECK(old->Identity() == PageGenerationId{});
        const auto pressure = slot.Begin(request);
        REQUIRE(pressure.HasError());
        CHECK(pressure.ErrorValue().code.Value() == PageReadErrors::Busy.code.Value());
        auto current = slot.Current()->BeginRead(fixture.request).Value();
        slot.Shutdown();
        slot.Shutdown();
        CHECK_FALSE(slot.Current());
        CHECK(slot.Begin(request).HasError());
        CHECK_FALSE(slot.Drained());
        CHECK(current.Complete().HasError());
        CHECK_FALSE(slot.Drained());
        CHECK(pending.Complete().HasError());
        CHECK(slot.Drained());
    }

    TEST_CASE("Rejected slot requests preserve the original pending update", "[vtx][qualification][slot]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider source;
        fixture.Publish(source);
        const auto request = fixture.Selection();
        PageProviderSlot slot{request.asset, fixture.limits, 65536};
        auto pending = slot.Begin(request).Value();
        auto foreign = request;
        foreign.asset = Assets::AssetId::FromBytes({99});
        foreign.profile.revision = 0;
        CancellationSource stop;
        stop.RequestCancellation();
        const auto cancelled = slot.Begin(foreign, stop.Token());
        REQUIRE(cancelled.HasError());
        CHECK(cancelled.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        const auto rejected = slot.Begin(foreign);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == ImportErrors::InvalidSource.code.Value());
        const auto busy = slot.Begin(request);
        REQUIRE(busy.HasError());
        CHECK(busy.ErrorValue().code.Value() == PageReadErrors::Busy.code.Value());

        REQUIRE(pending.Prepare(source).HasValue());
        const auto installed = slot.Commit(std::move(pending), request);
        REQUIRE(installed.HasValue());
        REQUIRE(slot.Current());
        CHECK(slot.Current()->Identity() == installed.Value());
        CHECK(slot.Current()->Load(request.asset, {}).HasValue());
        CHECK(slot.Begin(request).HasValue());
        slot.Shutdown();
        const auto closed = slot.Begin(foreign, stop.Token());
        REQUIRE(closed.HasError());
        CHECK(closed.ErrorValue().code.Value() == PageReadErrors::Closed.code.Value());
        CHECK(slot.Drained());
    }

    TEST_CASE("Provider updates cannot outlive owner authority or strand admission", "[vtx][provider][slot]") {
        ProviderFixture fixture;
        Assets::MemoryAssetProvider selected;
        fixture.Publish(selected);
        const auto request = fixture.Selection();
        PageProviderSlot slot{request.asset, fixture.limits, 65536};
        auto invalid = request;
        invalid.asset = Assets::AssetId::FromBytes({99});
        CHECK(slot.Begin(invalid).HasError());
        {
            auto abandoned = slot.Begin(request).Value();
        }
        auto update = slot.Begin(request).Value();
        SECTION("shutdown before preparation") {
            slot.Shutdown();
            CHECK_FALSE(slot.Drained());
            CHECK(update.Prepare(selected).HasError());
        }
        SECTION("shutdown after preparation") {
            REQUIRE(update.Prepare(selected).HasValue());
            slot.Shutdown();
            CHECK_FALSE(slot.Drained());
            CHECK(slot.Commit(std::move(update), request).HasError());
        }
        CHECK(slot.Drained());
        CHECK_FALSE(slot.Current());
    }

    TEST_CASE("Shutdown cancels an in-flight provider update even when the underlying load returns success", "[vtx][provider][slot]") {
        struct Paused final : Assets::IAssetProvider {
            Assets::MemoryAssetProvider source;
            mutable std::barrier<> entered{2};
            mutable std::barrier<> release{2};
            mutable std::size_t reads{};

            Result<bool> Exists(Assets::AssetId id, const CancellationToken &stop) const override {
                return source.Exists(id, stop);
            }

            Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &) const override {
                auto bytes = source.Load(id, {});
                if (++reads == 1) {
                    entered.arrive_and_wait();
                    release.arrive_and_wait();
                }
                return bytes;
            }
        } publication;

        ProviderFixture fixture;
        fixture.Publish(publication.source);
        PageProviderSlot slot{fixture.source.asset, fixture.limits, 65536};
        auto pending = slot.Begin(fixture.Selection()).Value();
        bool cancelled{};
        std::jthread worker([update = std::move(pending), &publication, &cancelled]() mutable {
            const auto outcome = update.Prepare(publication);
            cancelled = outcome.HasError() && outcome.ErrorValue().code.Value() == ExtractionCancelled.code.Value();
        });
        publication.entered.arrive_and_wait();
        slot.Shutdown();
        const auto early = slot.Drained();
        publication.release.arrive_and_wait();
        worker.join();
        CHECK_FALSE(early);
        CHECK(cancelled);
        CHECK(publication.reads == 1);
        CHECK(slot.Drained());
        CHECK_FALSE(slot.Current());
    }
}  // namespace Horo::VirtualTexture
