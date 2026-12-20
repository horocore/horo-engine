#include "Horo/Foundation/JobSystem.h"
#include "Horo/VirtualTexture/PageReadAdmission.h"
#include "PageProviderFixture.h"

#include <limits>

namespace Horo::VirtualTexture {
    namespace {
        struct AdmissionFixture final {
            Tests::ProviderFixture texture;
            std::shared_ptr<PageProvider> provider = texture.Create();
            JobSystem jobs{{.workerCount = 0, .maxQueuedJobs = 1}};
            PageReadAllowance allowance{3, 5, 7, 11, 3, 2, 4096, 1000, 2};
            std::array<PendingPageRead, 3> pending{};

            AdmissionFixture() {
                for (std::uint32_t i = 0; i < pending.size(); ++i) {
                    auto request = texture.request;
                    request.page.x = i;
                    request.operation += i;
                    pending[i] = {{request, 3, 5, 7, 11}, {1 + i, {}}, false, 100, allowance.tick};
                }
            }

            auto Dispatch() {
                return DispatchPageRead(*provider, jobs, allowance, pending);
            }
        };
    }  // namespace

    TEST_CASE("Sustained maximum priority churn cannot starve same-class aged pages", "[vtx][admission][starvation]") {
        AdmissionFixture f;
        f.allowance.ticksPerPriorityStep = 1;
        const auto start = f.allowance.tick;
        f.pending[0].priority = 255;
        f.pending[1].priority = f.pending[2].priority = 0;
        // A new top-priority request arrives every tick. Two older pages must win at saturation in coordinate order.
        for (std::size_t tick = 0; tick <= 256; ++tick) {
            CAPTURE(tick);
            f.allowance.tick = start + tick;
            f.pending[0].queuedAt = f.allowance.tick;
            auto next = f.Dispatch();
            REQUIRE(next.HasValue());
            REQUIRE(next.Value());
            const auto selected = next.Value()->index;
            REQUIRE(selected == (tick < 255 ? 0 : tick - 254));
            REQUIRE(f.jobs.AdmissionSnapshot().queued[2] == 1);
            next.Value()->group->Shutdown();
            REQUIRE(f.jobs.AdmissionSnapshot().queued[2] == 0);
            REQUIRE(f.provider->ReadPressure().value().outstanding == 0);
            f.pending[selected].queuedAt = f.allowance.tick;
            f.pending[selected].scope.request.operation += f.pending.size();
        }
        CHECK(f.provider->ReadPressure().value().busyRejections == 0);
    }

    TEST_CASE("Repeated coalescing and replacement share one scheduler and provider slot", "[vtx][admission][churn]") {
        AdmissionFixture f;
        for (std::size_t tick = 0; tick < 32; ++tick) {
            CAPTURE(tick);
            const auto selected = tick % f.pending.size();
            auto &entry = f.pending[selected];
            entry.required = true;
            CancellationSource first, second;
            entry.consumer.cancellation = first.Token();
            auto dispatch = f.Dispatch();
            REQUIRE(dispatch.HasValue());
            REQUIRE(dispatch.Value());
            REQUIRE(dispatch.Value()->index == selected);
            auto &group = *dispatch.Value()->group;
            REQUIRE(group.Join(*f.provider, entry.scope, {17, second.Token()}).HasValue());
            first.RequestCancellation();
            REQUIRE_FALSE(group.Poll(*f.provider, entry.scope).Value());
            CHECK(f.jobs.AdmissionSnapshot().queued[2] == 1);
            const auto pressure = f.Dispatch();
            REQUIRE(pressure.HasError());
            CHECK(pressure.ErrorValue().code.Value() == PageReadErrors::Busy.code.Value());

            if (tick % 2 == 0) {
                second.RequestCancellation();
                REQUIRE(group.Poll(*f.provider, entry.scope).HasError());
                CHECK(group.Snapshot().phase == PageReadPhase::Cancelled);
            } else {
                auto replacement = f.texture.Create();
                REQUIRE(group.Poll(*replacement, entry.scope).HasError());
                CHECK(group.Snapshot().phase == PageReadPhase::Stale);
                f.provider = std::move(replacement);
            }
            CHECK(f.jobs.AdmissionSnapshot().queued[2] == 0);
            CHECK(f.jobs.AdmissionSnapshot().rejected[2] == 0);
            entry.required = false;
            entry.consumer.cancellation = {};
            for (auto &candidate : f.pending) {
                candidate.scope.request.generation = f.provider->Identity();
                ++candidate.scope.request.operation;
            }
        }
        auto retry = f.Dispatch();
        REQUIRE(retry.HasValue());
        REQUIRE(retry.Value());
        f.jobs.Shutdown(ShutdownPolicy::Drain);
        const auto &selected = f.pending[retry.Value()->index];
        REQUIRE(retry.Value()->group->Poll(*f.provider, selected.scope).Value());
    }

    TEST_CASE("Page dispatch orders eligible demand without promoting optional work", "[vtx][admission]") {
        AdmissionFixture f;
        std::size_t selected{};
        SECTION("stable coordinate breaks a complete tie") {
            selected = 0;
        }
        SECTION("required demand wins even against a saturated optional page") {
            f.pending[0].queuedAt = 0;
            f.pending[1].required = true;
            f.pending[1].priority = 0;
            selected = 1;
        }
        SECTION("age saturates without wrapping and wins against fresh high priority") {
            f.allowance.tick = std::numeric_limits<std::uint64_t>::max();
            f.pending[0].queuedAt = f.pending[1].queuedAt = f.allowance.tick;
            f.pending[0].priority = 255;
            f.pending[2].priority = 0;
            selected = 2;
        }
        SECTION("aging advances only after a complete policy interval") {
            f.pending[0].queuedAt--;
            f.pending[2].priority++;
            selected = 2;
        }
        SECTION("a larger request remains queued outside the available allowance") {
            f.pending[0].required = true;
            ++f.pending[0].scope.request.maximumResultBytes;
            selected = 1;
        }
        const auto dispatch = f.Dispatch();
        REQUIRE(dispatch.HasValue());
        REQUIRE(dispatch.Value());
        CHECK(dispatch.Value()->index == selected);
        CHECK(f.jobs.AdmissionSnapshot().queued[2] == 1);
        CHECK(f.Dispatch().HasError());
        f.jobs.Shutdown(ShutdownPolicy::Drain);
        const auto &scope = f.pending[selected].scope;
        const auto delivery = dispatch.Value()->group->Poll(*f.provider, scope);
        REQUIRE(delivery.HasValue());
        REQUIRE(delivery.Value());
        CHECK(delivery.Value()->Snapshot().Scope().request == scope.request);
    }

    TEST_CASE("Rejected page queues submit no partial work and allow a fresh retry", "[vtx][admission]") {
        AdmissionFixture f;
        const auto original = f.pending;
        const auto allowance = f.allowance;
        SECTION("one excess queue entry") {
            --f.allowance.maximumCandidates;
        }
        SECTION("no completion storage") {
            f.allowance.maximumConsumers = 0;
        }
        SECTION("insufficient decoded bytes") {
            --f.allowance.decodedBytes;
        }
        SECTION("invalid aging policy") {
            f.allowance.ticksPerPriorityStep = 0;
        }
        SECTION("future tick in the last entry") {
            ++f.pending.back().queuedAt;
        }
        SECTION("duplicate page") {
            f.pending.back() = f.pending[1];
        }
        SECTION("unsorted inventory") {
            std::swap(f.pending[0], f.pending[2]);
        }
        SECTION("expired reservation") {
            ++f.pending.back().scope.reservationGeneration;
        }
        SECTION("reopened provider") {
            f.pending.back().scope.request.generation = f.texture.Create()->Identity();
        }
        CHECK(f.Dispatch().HasError());
        CHECK(f.jobs.AdmissionSnapshot().queued[2] == 0);
        f.pending = original;
        f.allowance = allowance;
        auto retry = f.Dispatch();
        REQUIRE(retry.HasValue());
        REQUIRE(retry.Value());
        retry.Value()->group->Shutdown();
        CHECK(f.provider->BeginRead(f.pending.front().scope.request).HasValue());
    }

    TEST_CASE("Page dispatch validates every live page before scheduling the winner", "[vtx][admission]") {
        AdmissionFixture f;
        auto &tail = f.pending.back().scope.request;
        const auto original = tail;
        auto expected = PageReadErrors::Missing.code.Value();
        SECTION("missing page beyond the last valid coordinate") {
            ++tail.page.x;
        }
        SECTION("a missing page still fails preflight when its request exceeds the allowance") {
            ++tail.page.x;
            tail.maximumResultBytes = f.allowance.decodedBytes + 1;
        }
        SECTION("decoded bytes cannot fit the last request") {
            --tail.maximumResultBytes;
            expected = ImportErrors::Capacity.code.Value();
        }
        const auto rejected = f.Dispatch();
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == expected);
        CHECK(f.jobs.AdmissionSnapshot().queued[2] == 0);
        CHECK(f.provider->BeginRead(f.pending.front().scope.request).HasValue());

        tail = original;
        const auto retry = f.Dispatch();
        REQUIRE(retry.HasValue());
        REQUIRE(retry.Value());
        CHECK(retry.Value()->index == 0);
    }

    TEST_CASE("Cancelled page coordinates do not block valid demand", "[vtx][admission]") {
        AdmissionFixture f;
        CancellationSource stop;
        stop.RequestCancellation();
        auto &tail = f.pending.back();
        ++tail.scope.request.page.x;
        tail.consumer.cancellation = stop.Token();
        const auto dispatch = f.Dispatch();
        REQUIRE(dispatch.HasValue());
        REQUIRE(dispatch.Value());
        CHECK(dispatch.Value()->index == 0);
    }

    TEST_CASE("Cancelled demand and scheduler backpressure do not leak a page reservation", "[vtx][admission]") {
        AdmissionFixture f;
        CancellationSource stop;
        stop.RequestCancellation();
        for (auto &entry : f.pending)
            entry.consumer.cancellation = stop.Token();
        const auto idle = f.Dispatch();
        REQUIRE(idle.HasValue());
        CHECK_FALSE(idle.Value());
        CHECK(f.jobs.AdmissionSnapshot().queued[2] == 0);

        f.pending[0].required = true;
        f.pending[1].consumer.cancellation = {};
        JobSystem full{{.workerCount = 0, .maxQueuedJobs = 1}};
        auto busy = full.Submit(JobDescriptor{.priority = JobPriority::Background}, [](const CancellationToken &) {
        });
        REQUIRE(busy.HasValue());
        const auto blocked = DispatchPageRead(*f.provider, full, f.allowance, f.pending);
        REQUIRE(blocked.HasError());
        CHECK(full.AdmissionSnapshot().rejected[2] == 1);
        CHECK(f.provider->BeginRead(f.pending[1].scope.request).HasValue());
        full.Shutdown(ShutdownPolicy::Drain);
        const auto retry = f.Dispatch();
        REQUIRE(retry.HasValue());
        REQUIRE(retry.Value());
        CHECK(retry.Value()->index == 1);
    }
}  // namespace Horo::VirtualTexture
