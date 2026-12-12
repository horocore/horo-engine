#include "Horo/VirtualTexture/PageReadGroup.h"
#include "Horo/Foundation/JobSystem.h"
#include "PageProviderFixture.h"

namespace Horo::VirtualTexture {
    namespace {
        /** @brief Keep the sole job queued until an explicit drain. The provider also admits exactly one read. */
        struct DemandFixture final {
            Tests::ProviderFixture texture;
            std::shared_ptr<PageProvider> provider = texture.Create();
            PageReadScope scope{texture.request, 3, 5, 7, 11};
            JobSystem jobs{{.workerCount = 0, .maxQueuedJobs = 1}};
            CancellationSource first;
            CancellationSource second;

            std::unique_ptr<PageReadGroup> Begin() {
                auto group = PageReadGroup::Begin(*provider, jobs, scope, {1, first.Token()}, 2);
                REQUIRE(group.HasValue());
                return std::move(group).Value();
            }
        };
    }  // namespace

    TEST_CASE("One virtual page queue slot serves bounded duplicate demand exactly once", "[vtx][demand]") {
        DemandFixture f;
        auto group = f.Begin();
        REQUIRE(group->Join(*f.provider, f.scope, {2, f.second.Token()}).HasValue());
        CHECK(group->Join(*f.provider, f.scope, {1, f.first.Token()}).HasValue());
        CHECK(group->Join(*f.provider, f.scope, {2, f.first.Token()}).HasError());
        const auto excess = group->Join(*f.provider, f.scope, {3, {}});
        REQUIRE(excess.HasError());
        CHECK(excess.ErrorValue().code.Value() == ImportErrors::Capacity.code.Value());
        CHECK(f.jobs.AdmissionSnapshot().queued[2] == 1);
        CHECK(f.jobs.AdmissionSnapshot().rejected[2] == 0);
        const auto pending = group->Poll(*f.provider, f.scope);
        REQUIRE(pending.HasValue());
        CHECK_FALSE(pending.Value());
        CHECK(f.provider->BeginRead(f.scope.request).HasError());

        f.jobs.Shutdown(ShutdownPolicy::Drain);
        CHECK(f.provider->BeginRead(f.scope.request).HasError());
        const auto delivered = group->Poll(*f.provider, f.scope);
        REQUIRE(delivered.HasValue());
        REQUIRE(delivered.Value());
        const auto &output = *delivered.Value();
        CHECK(f.provider->Matches(f.scope.request, output.page));
        CHECK(output.page.bytes.front() == std::byte{127});
        REQUIRE(output.consumers.size() == 2);
        CHECK(output.consumers[0].id == 1);
        CHECK(output.consumers[1].id == 2);
        CHECK(group->Poll(*f.provider, f.scope).HasError());
        CHECK(group->Join(*f.provider, f.scope, {3, {}}).HasError());
        CHECK(f.provider->BeginRead(f.scope.request).HasValue());
    }

    TEST_CASE("Consumer cancellation is independent before and after the shared decode", "[vtx][demand]") {
        DemandFixture f;
        auto group = f.Begin();
        REQUIRE(group->Join(*f.provider, f.scope, {2, f.second.Token()}).HasValue());
        std::uint64_t survivor{};
        SECTION("initial consumer cancels while queued") {
            f.first.RequestCancellation();
            const auto pending = group->Poll(*f.provider, f.scope);
            REQUIRE(pending.HasValue());
            CHECK_FALSE(pending.Value());
            CHECK(f.provider->BeginRead(f.scope.request).HasError());
            f.jobs.Shutdown(ShutdownPolicy::Drain);
            survivor = 2;
        }
        SECTION("joining consumer cancels after success") {
            f.jobs.Shutdown(ShutdownPolicy::Drain);
            f.second.RequestCancellation();
            survivor = 1;
        }
        const auto delivered = group->Poll(*f.provider, f.scope);
        REQUIRE(delivered.HasValue());
        REQUIRE(delivered.Value());
        REQUIRE(delivered.Value()->consumers.size() == 1);
        CHECK(delivered.Value()->consumers.front().id == survivor);
        CHECK(f.provider->Matches(f.scope.request, delivered.Value()->page));
    }

    TEST_CASE("Demand cannot cross provider or host generations", "[vtx][demand]") {
        DemandFixture f;
        auto group = f.Begin();
        f.jobs.Shutdown(ShutdownPolicy::Drain);
        auto current = f.scope;
        auto active = f.provider;
        SECTION("reopened identical provider") {
            active = f.texture.Create();
            current.request.generation = active->Identity();
        }
        SECTION("new descriptor") {
            ++current.descriptorGeneration;
        }
        SECTION("device replacement") {
            ++current.deviceGeneration;
        }
        SECTION("new reservation") {
            ++current.reservation;
        }
        SECTION("reservation replacement") {
            ++current.reservationGeneration;
        }
        SECTION("different owner operation") {
            ++current.request.operation;
        }
        SECTION("different coordinate") {
            --current.request.page.x;
        }
        CHECK(group->Join(*active, current, {2, {}}).HasError());
        CHECK(group->Join(*f.provider, f.scope, {2, {}}).HasValue());
        const auto stale = group->Poll(*active, current);
        REQUIRE(stale.HasError());
        CHECK(stale.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        CHECK(group->Poll(*f.provider, f.scope).HasError());
        CHECK(f.provider->BeginRead(f.scope.request).HasValue());
    }

    TEST_CASE("Final cancellation and retirement release group admission without waiting", "[vtx][demand]") {
        DemandFixture f;
        auto group = f.Begin();
        SECTION("cancel all demand") {
            REQUIRE(group->Join(*f.provider, f.scope, {2, f.second.Token()}).HasValue());
            f.first.RequestCancellation();
            f.second.RequestCancellation();
            const auto cancelled = group->Poll(*f.provider, f.scope);
            REQUIRE(cancelled.HasError());
            CHECK(cancelled.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        }
        SECTION("owner closes while queued") {
            group->Shutdown();
            group->Shutdown();
        }
        SECTION("scheduler cancels queued job") {
            f.jobs.Shutdown(ShutdownPolicy::Cancel);
            CHECK(group->Poll(*f.provider, f.scope).HasError());
        }
        SECTION("abandon") {
            group.reset();
        }
        if (group)
            CHECK(group->Poll(*f.provider, f.scope).HasError());
        CHECK(f.provider->BeginRead(f.scope.request).HasValue());
    }

    TEST_CASE("Rejected page demand never consumes provider capacity", "[vtx][demand]") {
        DemandFixture f;
        std::size_t count = 1;
        SECTION("empty budget") {
            count = 0;
        }
        SECTION("zero reservation") {
            f.scope.reservation = 0;
        }
        SECTION("cancelled initial consumer") {
            f.first.RequestCancellation();
        }
        SECTION("scheduler closed") {
            f.jobs.Shutdown(ShutdownPolicy::Cancel);
        }
        SECTION("insufficient output budget") {
            --f.scope.request.maximumResultBytes;
        }
        CHECK(PageReadGroup::Begin(*f.provider, f.jobs, f.scope, {1, f.first.Token()}, count).HasError());
        CHECK(f.provider->BeginRead(f.texture.request).HasValue());
    }
}  // namespace Horo::VirtualTexture
