#include "Horo/Foundation/JobSystem.h"
#include "Horo/VirtualTexture/PageReadAdmission.h"
#include "PageProviderFixture.h"

#include <limits>

namespace Horo::VirtualTexture {
    namespace {
        struct EvictionFixture final {
            Tests::ProviderFixture texture;
            std::shared_ptr<PageProvider> provider = texture.Create();
            PageReadAllowance allowance{3, 5, 7, 11, 3, 0, 0, 100, 0};
            PageEvictionPressure pressure{5000, 10};

            DecodedPageDemand Decode(PageCoordinate coordinate, std::uint64_t operation) {
                auto request = texture.request;
                request.page = coordinate;
                request.operation = operation;
                request.maximumResultBytes = 8192;
                JobSystem jobs{{.workerCount = 0, .maxQueuedJobs = 1}};
                const PageReadScope scope{request, 3, 5, 7, 11};
                auto group = PageReadGroup::Begin(*provider, jobs, scope, {1, {}}, 1);
                REQUIRE(group.HasValue());
                jobs.Shutdown(ShutdownPolicy::Drain);
                auto result = group.Value()->Poll(*provider, scope);
                REQUIRE(result.HasValue());
                REQUIRE(result.Value());
                return *std::move(result).Value();
            }

            std::array<DecodedPageDemand, 3> deliveries{Decode({0, 0, 0}, 1), Decode({0, 1, 0}, 2), Decode({1, 0, 0}, 3)};
            std::array<DecodedPageCandidate, 3> candidates{{{deliveries[0].Snapshot(), PageRetention::Disposable, 50, 90},
                                                            {deliveries[1].Snapshot(), PageRetention::Disposable, 50, 90},
                                                            {deliveries[2].Snapshot(), PageRetention::Disposable, 50, 90}}};

            auto Select() const {
                return SelectDecodedPageVictim(*provider, allowance, pressure, candidates);
            }
        };
    }  // namespace

    TEST_CASE("Decoded eviction ranks priority, age and fine coordinates without releasing the delivery", "[vtx][eviction]") {
        EvictionFixture f;
        auto selected = f.Select();
        REQUIRE(selected.HasValue());
        CHECK(selected.Value().index == 0);
        CHECK(selected.Value().candidateBytes == 4096);
        CHECK(selected.Value().remainingBytes == 904);
        CHECK(f.deliveries[0].Borrow(*f.provider, f.candidates[0].page.Scope(), {1, {}}).HasValue());
        CHECK(f.provider->ReadPressure().value().outstanding == 0);
        f.candidates[2].lastDemandTick = 10;
        CHECK(f.Select().Value().index == 2);
        --f.candidates[1].priority;
        CHECK(f.Select().Value().index == 1);
        ++f.candidates[1].lastDemandTick;
        CHECK(f.Select().Value().index == 2);
        f.pressure.requestedBytes = 1;
        CHECK(f.Select().Value().remainingBytes == 0);
        f.pressure.requestedBytes = 0;
        CHECK_FALSE(f.Select().Value().index);
    }

    TEST_CASE("Pressure cannot bypass retention or idle hysteresis", "[vtx][eviction]") {
        EvictionFixture f;
        f.allowance.tick = std::numeric_limits<std::uint64_t>::max();
        f.candidates[0] = {f.deliveries[0].Snapshot()};
        f.candidates[1].lastDemandTick = f.allowance.tick - 9;
        for (auto protection : {PageRetention::Required, PageRetention::Pinned, PageRetention::Uploading, PageRetention::Replacing,
                                PageRetention::Retiring}) {
            f.candidates[2].retention = protection;
            const auto selected = f.Select();
            REQUIRE(selected.HasValue());
            CHECK_FALSE(selected.Value().index);
            CHECK(selected.Value().candidateBytes == 0);
            CHECK(selected.Value().remainingBytes == f.pressure.requestedBytes);
        }
        --f.candidates[1].lastDemandTick;
        CHECK(f.Select().Value().index == 1);
    }

    TEST_CASE("A bad final delivery rejects the entire eviction proposal", "[vtx][eviction]") {
        EvictionFixture f;
        auto expected = ImportErrors::InvalidSource.code.Value();
        std::shared_ptr<PageProvider> other;
        auto &last = f.candidates.back();
        last.retention = PageRetention::Pinned;
        SECTION("future demand") {
            last.lastDemandTick = f.allowance.tick + 1;
        }
        SECTION("duplicate page") {
            last.page = f.candidates[0].page;
        }
        SECTION("unknown retention") {
            last.retention = static_cast<PageRetention>(255);
            expected = ImportErrors::Unsupported.code.Value();
        }
        SECTION("inventory over grant") {
            --f.allowance.maximumCandidates;
            expected = ImportErrors::Capacity.code.Value();
        }
        SECTION("replaced reservation") {
            ++f.allowance.reservationGeneration;
            expected = ImportErrors::Stale.code.Value();
        }
        SECTION("identical content from a different provider opening") {
            other = f.provider;
            f.provider = f.texture.Create();
            f.deliveries.back() = f.Decode({1, 0, 0}, 3);
            last.page = f.deliveries.back().Snapshot();
            f.provider.swap(other);
            expected = ImportErrors::Stale.code.Value();
        }
        SECTION("shutdown") {
            f.provider->Shutdown();
            expected = PageReadErrors::Closed.code.Value();
        }
        auto rejected = f.Select();
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == expected);
    }
}  // namespace Horo::VirtualTexture
