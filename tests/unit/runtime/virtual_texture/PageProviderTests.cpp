#include "Horo/VirtualTexture/PageProvider.h"
#include "RecordingImmutableFiles.h"

#include <array>
#include <barrier>
#include <catch2/catch_test_macros.hpp>
#include <thread>
#include <utility>

namespace Horo::VirtualTexture {
    namespace {
        struct ProviderFixture {
            TestSupport::RecordingImmutableFiles files;
            Assets::AssetCookCache cache{files};
            std::array<std::byte, 129> pixels{};
            TargetProfile profile{AssetCookTargetId::Parse("linux-x64").Value(), 9, 129, pixels.size(), 10, true};
            ImportRequest source{Assets::AssetId::FromBytes({4}), 3, profile.target, 9,
                                 {ImportSchemaVersion, 64, 0, MipPolicy::FullChain, Compression::Lossless, Semantic::Mask},
                                 129, 1, PixelFormat::R8, pixels};
            PageCookOptions options{4, 40960, 65536, {}, ComputeSha256({})};
            PageGenerationLease generation;
            PageReadRequest request;
            PageProviderLimits limits{1, 4096, 65536};

            ProviderFixture() {
                pixels.back() = std::byte{127};
                generation = CookPageGeneration(source, 3, profile, options, cache).Value();
                request = {generation->manifest.digest, {0, 2, 0}, 17, 4096};
            }

            std::shared_ptr<PageProvider> Create() const {
                Assets::MemoryAssetProvider published;
                published.Insert(generation->manifest.id, generation->manifest.envelope);
                for (const auto &pack : generation->packs)
                    published.Insert(pack.id, pack.envelope);
                auto result = PageProvider::Create(published, generation, limits);
                REQUIRE(result.HasValue());
                return std::move(result).Value();
            }
        };
    }  // namespace

    TEST_CASE("An owned page read decodes the exact range and echoes the worker identity", "[vtx][provider]") {
        ProviderFixture fixture;
        auto provider = fixture.Create();
        auto handle = provider->BeginRead(fixture.request).Value();
        const auto page = handle.Complete();
        REQUIRE(page.HasValue());
        CHECK(page.Value().request.generation == fixture.generation->manifest.digest);
        CHECK(page.Value().request.operation == 17);
        CHECK(page.Value().request.page == fixture.request.page);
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
        SECTION("other generation") { request.generation = {}; }
        SECTION("zero operation") { request.operation = 0; }
        SECTION("no such column") { ++request.page.x; }
        SECTION("no such level") { request.page.mip = 8; }
        SECTION("result one byte too large") { --request.maximumResultBytes; }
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
        auto replacement = fixture.Create();
        CHECK(replacement->BeginRead(fixture.request).HasError());
        provider->Shutdown();
        CHECK_FALSE(old.expired());
        CHECK(provider->BeginRead(fixture.request).HasError());
        provider.reset();
        REQUIRE(pending.Complete().HasError());
        CHECK(old.expired());
        fixture.request.generation = fixture.generation->manifest.digest;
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
        CHECK(first.Complete().Value().request.operation == fixture.request.operation);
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
}  // namespace Horo::VirtualTexture
