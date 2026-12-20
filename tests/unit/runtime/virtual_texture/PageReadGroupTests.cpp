#include "Horo/Foundation/JobSystem.h"
#include "Horo/VirtualTexture/PageProviderSlot.h"
#include "Horo/VirtualTexture/PageReadGroup.h"
#include "PageProviderFixture.h"

#include <type_traits>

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

    TEST_CASE("Page snapshots advance only on admitted consumers and one terminal outcome", "[vtx][demand][snapshot]") {
        DemandFixture f;
        auto group = f.Begin();
        const auto initial = group->Snapshot();
        REQUIRE(initial == PageReadSnapshot{f.scope, PageReadPhase::Reading, 1, 1});
        REQUIRE(group->Join(*f.provider, f.scope, {1, f.first.Token()}).HasValue());
        REQUIRE_FALSE(group->Poll(*f.provider, f.scope).Value());
        CHECK(group->Snapshot() == initial);
        REQUIRE(group->Join(*f.provider, f.scope, {2, f.second.Token()}).HasValue());
        REQUIRE(group->Join(*f.provider, f.scope, {3, {}}).HasError());
        CHECK(group->Snapshot() == PageReadSnapshot{f.scope, PageReadPhase::Reading, 2, 2});

        f.first.RequestCancellation();
        f.jobs.Shutdown(ShutdownPolicy::Drain);
        CHECK(group->Snapshot().phase == PageReadPhase::Reading);
        auto delivered = group->Poll(*f.provider, f.scope);
        REQUIRE(delivered.HasValue());
        REQUIRE(delivered.Value());
        CHECK(delivered.Value()->Snapshot().ConsumerCount() == 1);
        const auto terminal = group->Snapshot();
        CHECK(terminal == PageReadSnapshot{f.scope, PageReadPhase::Decoded, 3, 2});
        group->Shutdown();
        CHECK(group->Poll(*f.provider, f.scope).HasError());
        CHECK(group->Snapshot() == terminal);
        CHECK(initial.phase == PageReadPhase::Reading);
    }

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
        const auto bytes = output.Borrow(*f.provider, f.scope, {1, f.first.Token()});
        REQUIRE(bytes.HasValue());
        CHECK(bytes.Value().front() == std::byte{127});
        REQUIRE(output.Snapshot().ConsumerCount() == 2);
        CHECK(output.ConsumerId(0) == 1);
        CHECK(output.ConsumerId(1) == 2);
        CHECK_FALSE(output.ConsumerId(2));
        CHECK(group->Poll(*f.provider, f.scope).HasError());
        CHECK(group->Join(*f.provider, f.scope, {3, {}}).HasError());
        CHECK(f.provider->BeginRead(f.scope.request).HasValue());
    }

    TEST_CASE("A full consumer reservation stays stable until the original owner polls cancellation", "[vtx][demand]") {
        DemandFixture f;
        auto group = f.Begin();
        const PageConsumer second{2, f.second.Token()};
        REQUIRE(group->Join(*f.provider, f.scope, second).HasValue());
        const auto before = group->Snapshot();
        const auto retirement = group->Retirement().value();
        f.jobs.Shutdown(ShutdownPolicy::Cancel);

        CHECK(group->Join(*f.provider, f.scope, second).HasValue());
        const auto rebound = group->Join(*f.provider, f.scope, {2, f.first.Token()});
        REQUIRE(rebound.HasError());
        CHECK(rebound.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        const auto excess = group->Join(*f.provider, f.scope, {3, {}});
        REQUIRE(excess.HasError());
        CHECK(excess.ErrorValue().code.Value() == ImportErrors::Capacity.code.Value());
        CHECK(group->Snapshot() == before);
        CHECK_FALSE(retirement.IsRetired());
        CHECK(f.provider->ReadPressure()->outstanding == 1);

        const auto original = group->Poll(*f.provider, f.scope);
        REQUIRE(original.HasError());
        CHECK(original.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        CHECK(retirement.IsRetired());
        CHECK(f.provider->ReadPressure()->outstanding == 0);
    }

    TEST_CASE("Late page consumers join only deliverable work without consuming the original result", "[vtx][demand]") {
        DemandFixture f;
        auto group = f.Begin();
        const PageConsumer second{2, f.second.Token()};
        SECTION("scheduler cancelled the queued decode") {
            f.jobs.Shutdown(ShutdownPolicy::Cancel);
            const auto joined = group->Join(*f.provider, f.scope, second);
            REQUIRE(joined.HasError());
            CHECK(joined.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
            CHECK(f.provider->BeginRead(f.scope.request).HasError());
            const auto original = group->Poll(*f.provider, f.scope);
            REQUIRE(original.HasError());
            CHECK(original.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        }
        SECTION("successful decode awaits owner delivery") {
            f.jobs.Shutdown(ShutdownPolicy::Drain);
            REQUIRE(group->Join(*f.provider, f.scope, second).HasValue());
            f.first.RequestCancellation();
            const auto delivered = group->Poll(*f.provider, f.scope);
            REQUIRE(delivered.HasValue());
            REQUIRE(delivered.Value());
            CHECK(delivered.Value()->Snapshot().ConsumerCount() == 1);
            CHECK(delivered.Value()->Borrow(*f.provider, f.scope, second).HasValue());
        }
        CHECK(group->Poll(*f.provider, f.scope).HasError());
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
        REQUIRE(delivered.Value()->Snapshot().ConsumerCount() == 1);
        CHECK(delivered.Value()->ConsumerId(0) == survivor);
        const auto token = survivor == 1 ? f.first.Token() : f.second.Token();
        CHECK(delivered.Value()->Borrow(*f.provider, f.scope, {survivor, token}).HasValue());
    }

    TEST_CASE("Deferred use rechecks the full delivered scope and original consumer", "[vtx][demand][snapshot]") {
        static_assert(!std::is_copy_constructible_v<DecodedPageDemand>);
        static_assert(!std::is_aggregate_v<DecodedPageDemand>);
        static_assert(!std::is_default_constructible_v<DecodedPageSnapshot>);
        DemandFixture f;
        auto group = f.Begin();
        const PageConsumer first{1, f.first.Token()};
        const PageConsumer second{2, f.second.Token()};
        REQUIRE(group->Join(*f.provider, f.scope, second).HasValue());
        f.jobs.Shutdown(ShutdownPolicy::Drain);
        auto delivered = group->Poll(*f.provider, f.scope).Value();
        REQUIRE(delivered);
        group.reset();
        const auto snapshot = delivered->Snapshot();
        CHECK(snapshot.Scope() == f.scope);
        CHECK(snapshot.DecodedBytes() == 4096);
        REQUIRE(delivered->Borrow(*f.provider, f.scope, first).HasValue());

        auto current = snapshot.Scope();
        auto active = f.provider;
        auto consumer = first;
        SECTION("descriptor replaced") {
            ++current.descriptorGeneration;
        }
        SECTION("new device generation") {
            ++current.deviceGeneration;
        }
        SECTION("reservation replaced") {
            ++current.reservation;
        }
        SECTION("reservation recycled") {
            ++current.reservationGeneration;
        }
        SECTION("operation superseded") {
            ++current.request.operation;
        }
        SECTION("provider reopened with identical bytes") {
            active = f.texture.Create();
        }
        SECTION("unknown consumer with an admitted token") {
            consumer.id = 3;
        }
        SECTION("same consumer ID and a different token") {
            consumer.cancellation = second.cancellation;
        }
        const auto rejected = delivered->Borrow(*active, current, consumer);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        CHECK(snapshot.Scope() == f.scope);
        f.first.RequestCancellation();
        const auto cancelled = delivered->Borrow(*f.provider, f.scope, first);
        REQUIRE(cancelled.HasError());
        CHECK(cancelled.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        CHECK(delivered->Borrow(*f.provider, f.scope, second).HasValue());
        delivered.reset();
        CHECK(snapshot.ConsumerCount() == 2);
    }

    TEST_CASE("CPU delivery and its detached snapshot do not pin retired provider storage", "[vtx][demand][snapshot]") {
        Tests::ProviderFixture f;
        Assets::MemoryAssetProvider published;
        f.Publish(published);
        const auto selection = f.Selection();
        PageProviderSlot slot{selection.asset, f.limits, selection.maximumGenerationBytes};
        auto pending = slot.Begin(selection).Value();
        REQUIRE(pending.Prepare(published).HasValue());
        f.request.generation = slot.Commit(std::move(pending), selection).Value();
        const auto provider = slot.Current();
        const PageReadScope scope{f.request, 3, 5, 7, 11};
        const PageConsumer consumer{1, {}};
        JobSystem jobs{{.workerCount = 0}};
        auto group = PageReadGroup::Begin(*provider, jobs, scope, consumer, 1).Value();
        jobs.Shutdown(ShutdownPolicy::Drain);
        const auto delivered = group->Poll(*provider, scope).Value();
        REQUIRE(delivered);
        const auto snapshot = delivered->Snapshot();
        const auto terminal = group->Snapshot();
        group.reset();
        slot.Shutdown();
        CHECK(terminal == PageReadSnapshot{scope, PageReadPhase::Decoded, 2, 1});
        CHECK(slot.Drained());
        CHECK(delivered->Borrow(*provider, scope, consumer).HasError());
        CHECK(snapshot.Scope() == scope);
        CHECK(snapshot.DecodedBytes() == 4096);
    }

    TEST_CASE("Demand cannot cross provider or host generations", "[vtx][demand]") {
        DemandFixture f;
        auto group = f.Begin();
        const auto retirement = group->Retirement().value();
        CHECK_FALSE(retirement.IsRetired());
        f.jobs.Shutdown(ShutdownPolicy::Drain);
        auto current = f.scope;
        auto active = f.provider;
        SECTION("reopened identical provider") {
            active = f.texture.Create();
            current.request.generation = active->Identity();
        }
        SECTION("reopened provider with the old owner scope") {
            active = f.texture.Create();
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
        group->Shutdown();
        CHECK(group->Snapshot() == PageReadSnapshot{f.scope, PageReadPhase::Stale, 3, 2});
        CHECK(group->Poll(*f.provider, f.scope).HasError());
        CHECK(retirement.IsRetired());
        CHECK(f.provider->BeginRead(f.scope.request).HasValue());
    }

    TEST_CASE("Final cancellation and retirement release group admission without waiting", "[vtx][demand]") {
        DemandFixture f;
        auto group = f.Begin();
        const auto retirement = group->Retirement().value();
        CHECK_FALSE(retirement.IsRetired());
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
        if (group) {
            const auto terminal = group->Snapshot();
            CHECK(terminal.phase == PageReadPhase::Cancelled);
            CHECK(terminal.revision == terminal.registeredConsumers + 1);
            CHECK(group->Poll(*f.provider, f.scope).HasError());
            CHECK(group->Snapshot() == terminal);
        }
        CHECK(retirement.IsRetired());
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
