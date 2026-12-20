#include "AllocationProbe.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Foundation/JobAdmission.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/VirtualTexture/PageProviderSlot.h"
#include "PageProviderFixture.h"

#include <barrier>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <latch>
#include <semaphore>
#include <thread>

namespace Horo::VirtualTexture {
    using Tests::ProviderFixture;

    TEST_CASE("Page admission keeps its cancellation source when a host rebinds its token", "[vtx][provider][rebind]") {
        struct Publication final : Assets::IAssetProvider {
            Assets::MemoryAssetProvider source;
            mutable CancellationSource stop;
            mutable CancellationToken caller{stop.Token()};
            mutable std::size_t reads{};

            Result<bool> Exists(Assets::AssetId id, const CancellationToken &token) const override {
                return source.Exists(id, token);
            }

            Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &token) const override {
                auto bytes = source.Load(id, token);
                if (++reads == 1) {
                    stop.RequestCancellation();
                    caller = {};
                }
                return bytes;
            }
        } publication;

        ProviderFixture fixture;
        fixture.Publish(publication.source);
        const bool cold = GENERATE(false, true);
        const auto admit = [&] {
            return cold ? PageProvider::Open(publication, fixture.Selection(), fixture.limits, publication.caller)
                        : PageProvider::Create(publication, fixture.generation, fixture.limits, publication.caller);
        };
        const auto cancelled = admit();
        REQUIRE(cancelled.HasError());
        CHECK(cancelled.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        CHECK(publication.reads == 1);
        CHECK(admit().HasValue());
    }

    namespace {
        /** @brief Keeps a single CPU worker busy until the fixture leaves scope, including on assertion failure. */
        struct HeldCpuWorker final {
            std::latch entered{1}, release{1};
            JobHandle job;

            explicit HeldCpuWorker(JobSystem &jobs) {
                auto submitted = jobs.Submit({}, [this](const CancellationToken &) {
                    entered.count_down();
                    release.wait();
                });
                REQUIRE(submitted.HasValue());
                job = std::move(submitted).Value();
                entered.wait();
            }

            ~HeldCpuWorker() {
                release.count_down();
                (void)job.Wait();
            }
        };
    }  // namespace

    TEST_CASE("Abandoned page jobs return scheduler capacity without a worker", "[vtx][provider][abandon]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        JobSystem jobs{{.workerCount = 0, .maxQueuedJobs = 1}};
        SECTION("destruction") {
            auto job = provider->ReadAsync(jobs, fixture.request).Value();
            CHECK(jobs.AdmissionSnapshot().queued[2] == 1);
        }
        SECTION("move assignment releases only the replaced job") {
            auto job = provider->ReadAsync(jobs, fixture.request).Value();
            JobSystem other{{.workerCount = 0, .maxQueuedJobs = 1}};
            const auto replacement = fixture.Create();
            auto next = replacement->ReadAsync(other, fixture.request).Value();
            const auto previous = job.Retirement().value();
            const auto successor = next.Retirement().value();
            job = std::move(next);
            CHECK(previous.IsRetired());
            CHECK_FALSE(next.Retirement());
            CHECK_FALSE(successor.IsRetired());
            CHECK_FALSE(next.Snapshot());
            CHECK(other.AdmissionSnapshot().queued[2] == 1);
            other.Shutdown(ShutdownPolicy::Drain);
            REQUIRE(job.Poll(*replacement, fixture.request).Value());
            CHECK(successor.IsRetired());
            fixture.request.generation = provider->Identity();
        }
        CHECK(jobs.AdmissionSnapshot().queued[2] == 0);
        auto retry = provider->ReadAsync(jobs, fixture.request);
        REQUIRE(retry.HasValue());
        jobs.Shutdown(ShutdownPolicy::Drain);
        CHECK(std::move(retry).Value().Poll(*provider, fixture.request).Value());
    }

    TEST_CASE("Cancelling a running page read keeps the CPU charge live until decode exits", "[vtx][provider][retirement]") {
        struct DecodePause final {
            std::size_t extent;
            std::binary_semaphore entered{0};
            std::binary_semaphore resume{0};

            static void Observe(std::size_t bytes, void *context) noexcept {
                auto &pause = *static_cast<DecodePause *>(context);
                if (bytes == pause.extent) {
                    pause.extent = 0;
                    pause.entered.release();
                    pause.resume.acquire();
                }
            }
        };

        ProviderFixture fixture;
        const auto provider = fixture.Create();
        JobSystem jobs{{.workerCount = 0, .maxQueuedJobs = 1}};
        auto job = provider->ReadAsync(jobs, fixture.request).Value();
        const auto retirement = job.Retirement().value();
        DecodePause pause{fixture.generation->encoding.PageBytes()};
        // Draining a zero-worker scheduler runs the decode on this thread under its local allocation probe.
        std::jthread worker([&] {
            Horo::Tests::AllocationProbe::ScopedObserver observer{DecodePause::Observe, &pause};
            jobs.Shutdown(ShutdownPolicy::Drain);
        });
        const bool entered = pause.entered.try_acquire_for(std::chrono::seconds{5});
        job.Cancel();
        const bool premature = retirement.IsRetired();
        pause.resume.release();
        worker.join();
        REQUIRE(entered);
        CHECK_FALSE(premature);
        CHECK_FALSE(job.Retirement());
        CHECK(retirement.IsRetired());
        CHECK(provider->BeginRead(fixture.request).HasValue());
    }

    TEST_CASE("Cancelled scheduler work keeps the page slot until terminal polling", "[vtx][provider][async-page]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        JobSystem jobs{{.workerCount = 0, .maxQueuedJobs = 1}};
        auto job = provider->ReadAsync(jobs, fixture.request).Value();
        const auto retirement = job.Retirement().value();
        jobs.Shutdown(ShutdownPolicy::Cancel);
        const auto retry = provider->BeginRead(fixture.request);
        REQUIRE(retry.HasError());
        CHECK(retry.ErrorValue().code.Value() == PageReadErrors::Busy.code.Value());
        CHECK_FALSE(retirement.IsRetired());

        const auto cancelled = job.Poll(*provider, fixture.request);
        REQUIRE(cancelled.HasError());
        CHECK(cancelled.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        CHECK(retirement.IsRetired());
        const auto repeated = job.Poll(*provider, fixture.request);
        REQUIRE(repeated.HasError());
        CHECK(repeated.ErrorValue().code.Value() == PageReadErrors::Closed.code.Value());
        CHECK(provider->BeginRead(fixture.request).HasValue());
    }

    TEST_CASE("Scheduled page output retains its only slot until owner delivery", "[vtx][provider][async-page]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        JobSystem jobs;
        auto job = provider->ReadAsync(jobs, fixture.request).Value();
        jobs.Shutdown(ShutdownPolicy::Drain);
        const auto retirement = job.Retirement().value();
        CHECK_FALSE(retirement.IsRetired());
        const auto snapshot = job.Snapshot();
        REQUIRE(snapshot);
        CHECK(snapshot->state == JobState::Succeeded);
        CHECK(snapshot->progress.phase == "page.decode");
        CHECK(snapshot->progress.value == 1.0F);
        CHECK(provider->BeginRead(fixture.request).HasError());
        CHECK(provider->Load(fixture.source.asset, {}).HasError());
        auto result = job.Poll(*provider, fixture.request);
        REQUIRE(result.HasValue());
        REQUIRE(result.Value());
        CHECK(retirement.IsRetired());
        CHECK(provider->Matches(fixture.request, *result.Value()));
        CHECK(result.Value()->bytes.front() == std::byte{127});
        CHECK_FALSE(job.Snapshot());
        CHECK(job.Poll(*provider, fixture.request).HasError());
        CHECK(provider->BeginRead(fixture.request).HasValue());
    }

    TEST_CASE("Scheduled pages release admission on scheduler or provider rejection", "[vtx][provider][async-page]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        JobSystemConfig config;
        config.priorityQueues[2].capacity = 0;
        JobSystem jobs(config);
        auto small = fixture.request;
        --small.maximumResultBytes;
        const auto rejected = provider->ReadAsync(jobs, small);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == ImportErrors::Capacity.code.Value());
        const auto pressure = provider->ReadAsync(jobs, fixture.request);
        REQUIRE(pressure.HasError());
        CHECK(pressure.ErrorValue().code.Value() == PageReadErrors::Busy.code.Value());
        REQUIRE(pressure.ErrorValue().cause.Get());
        CHECK(IsJobAdmissionPressure(*pressure.ErrorValue().cause.Get()));
        CHECK(provider->BeginRead(fixture.request).HasValue());
        jobs.Shutdown(ShutdownPolicy::Cancel);
        const auto stopped = provider->ReadAsync(jobs, fixture.request);
        REQUIRE(stopped.HasError());
        CHECK(stopped.ErrorValue().code.Value() != PageReadErrors::Busy.code.Value());
        CHECK(provider->BeginRead(fixture.request).HasValue());
    }

    TEST_CASE("Rejected I/O waits keep the queued texture envelope charged until real completion", "[vtx][provider][envelope-wait]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        const auto id = fixture.source.asset;
        Assets::AssetRegistry registry;
        const Assets::AssetRecord record{id, Assets::AssetTypeId::Parse("core.vtx").Value(),
                                         ProjectPath::Parse("assets/terrain.vtx").Value(),
                                         ProjectPath::Parse("assets/terrain.vtx.horo").Value()};
        REQUIRE(registry.Publish({record}).status == Assets::AssetRegistryBuildStatus::Complete);
        JobSystem jobs({.workerCount = 1, .ioWorkerCount = 1});
        Assets::AssetLoadService service{jobs, *provider, 1};
        Assets::AssetLoadHandle load;
        {
            HeldCpuWorker blocker{jobs};
            load = service.LoadAsync(registry.Snapshot(), id).Value();
            JobDescriptor io;
            io.resource = JobResource::Io;
            auto observer = jobs.SubmitResult(io, [&](const CancellationToken &) {
                return load.Wait();
            });
            REQUIRE(observer.HasValue());
            const auto joined = observer.Value().Wait();
            REQUIRE(joined.HasError());
            CHECK(joined.ErrorValue().code.Value() == "job.wait_capacity_deadlock");
            CHECK(load.State() == Assets::AssetLoadState::Queued);
            const auto overflow = service.LoadAsync(registry.Snapshot(), id);
            REQUIRE(overflow.HasError());
            CHECK(overflow.ErrorValue().code.Value() == "asset.load.queue_full");
        }
        REQUIRE(load.Wait().HasValue());
        const auto delivered = load.TakeResult();
        REQUIRE(delivered.HasValue());
        CHECK(delivered.Value().bytes == fixture.generation->manifest.envelope);
        service.Shutdown();
        CHECK(service.LoadAsync(registry.Snapshot(), id).HasError());
    }

    TEST_CASE("Queued page delivery never waits for the busy CPU worker", "[vtx][provider][async-page]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        JobSystem jobs;
        HeldCpuWorker blocker{jobs};
        CancellationSource stop;
        {
            auto job = provider->ReadAsync(jobs, fixture.request, stop.Token()).Value();
            REQUIRE(job.Snapshot()->state == JobState::Queued);
            const auto pending = job.Poll(*provider, fixture.request);
            REQUIRE(pending.HasValue());
            CHECK_FALSE(pending.Value());
            CHECK(provider->BeginRead(fixture.request).HasError());
            SECTION("abandon") {}
            SECTION("cancel") {
                job.Cancel();
                job.Cancel();
                CHECK(provider->BeginRead(fixture.request).HasValue());
            }
            SECTION("parent cancellation") {
                stop.RequestCancellation();
                const auto cancelled = job.Poll(*provider, fixture.request);
                REQUIRE(cancelled.HasError());
                CHECK(cancelled.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
                CHECK(provider->BeginRead(fixture.request).HasValue());
            }
            SECTION("shutdown") {
                provider->Shutdown();
                const auto closed = job.Poll(*provider, fixture.request);
                REQUIRE(closed.HasError());
                CHECK(closed.ErrorValue().code.Value() == PageReadErrors::Closed.code.Value());
                CHECK_FALSE(job.Snapshot());
                return;
            }
        }
        CHECK(provider->BeginRead(fixture.request).HasValue());
    }

    TEST_CASE("Owner rejects obsolete scheduled pages even after successful decode", "[vtx][provider][async-page]") {
        ProviderFixture fixture;
        const auto provider = fixture.Create();
        const auto original = fixture.request;
        CancellationSource stop;
        JobSystem jobs;
        auto job = provider->ReadAsync(jobs, original, stop.Token()).Value();
        jobs.Shutdown(ShutdownPolicy::Drain);
        REQUIRE(job.Snapshot()->state == JobState::Succeeded);
        SECTION("same bytes reopened") {
            const auto replacement = fixture.Create();
            const auto stale = job.Poll(*replacement, original);
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        }
        SECTION("newer request") {
            ++fixture.request.operation;
            CHECK(job.Poll(*provider, fixture.request).HasError());
        }
        SECTION("cancelled parent") {
            stop.RequestCancellation();
            const auto cancelled = job.Poll(*provider, original);
            REQUIRE(cancelled.HasError());
            CHECK(cancelled.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
        }
        SECTION("parent cancellation precedes provider retirement and request replacement") {
            ++fixture.request.operation;
            provider->Shutdown();
            stop.RequestCancellation();
            const auto cancelled = job.Poll(*provider, fixture.request);
            REQUIRE(cancelled.HasError());
            CHECK(cancelled.ErrorValue().code.Value() == ExtractionCancelled.code.Value());
            CHECK_FALSE(job.Snapshot());
            return;
        }
        SECTION("provider retired") {
            provider->Shutdown();
            const auto closed = job.Poll(*provider, original);
            REQUIRE(closed.HasError());
            CHECK(closed.ErrorValue().code.Value() == PageReadErrors::Closed.code.Value());
            CHECK_FALSE(job.Snapshot());
            return;
        }
        CHECK_FALSE(job.Snapshot());
        CHECK(provider->BeginRead(original).HasValue());
    }

    TEST_CASE("Concurrent producers share a hard limit through replacement and shutdown", "[vtx][provider][page-pressure]") {
        ProviderFixture fixture;
        fixture.limits.maximumOutstanding = 4;
        Assets::MemoryAssetProvider selected;
        fixture.Publish(selected);
        const auto selection = fixture.Selection();
        PageProviderSlot slot{selection.asset, fixture.limits, 2 * selection.maximumGenerationBytes};
        const auto install = [&] {
            auto candidate = slot.Begin(selection).Value();
            REQUIRE(candidate.Prepare(selected).HasValue());
            REQUIRE(slot.Commit(std::move(candidate), selection).HasValue());
        };
        install();
        const auto previous = slot.Current();
        fixture.request.generation = previous->Identity();
        auto synchronous = previous->BeginRead(fixture.request).Value();
        JobSystem jobs({.workerCount = 2});
        constexpr std::size_t producers = 8;
        std::array<std::optional<Result<PageReadJob>>, producers> submitted;
        std::barrier start{producers};
        {
            std::array<std::jthread, producers> threads;
            for (std::size_t i = 0; i < producers; ++i) {
                threads[i] = std::jthread([&, i] {
                    auto request = fixture.request;
                    request.operation += i + 1;
                    start.arrive_and_wait();
                    submitted[i].emplace(previous->ReadAsync(jobs, request));
                });
            }
        }
        jobs.Shutdown(ShutdownPolicy::Drain);
        std::size_t accepted{};
        for (const auto &result : submitted) {
            REQUIRE(result);
            if (result->HasValue()) {
                ++accepted;
                REQUIRE(result->Value().Snapshot()->state == JobState::Succeeded);
            } else {
                CHECK(result->ErrorValue().code.Value() == PageReadErrors::Busy.code.Value());
            }
        }
        CHECK(accepted == fixture.limits.maximumOutstanding - 1);
        CHECK(previous->Load(selection.asset, {}).HasError());
        install();
        const auto current = slot.Current();
        CHECK(slot.Begin(selection).HasError());
        CHECK(synchronous.Complete().HasError());
        CHECK(current->Load(selection.asset, {}).HasValue());
        for (std::size_t i = 0; i < producers; ++i) {
            if (submitted[i]->HasError())
                continue;
            auto expected = fixture.request;
            expected.operation += i + 1;
            auto job = std::move(*submitted[i]).Value();
            const auto stale = job.Poll(*current, expected);
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        }
        CHECK(slot.Begin(selection).HasValue());
        fixture.request.generation = current->Identity();
        JobSystem next;
        auto pending = current->ReadAsync(next, fixture.request).Value();
        next.Shutdown(ShutdownPolicy::Drain);
        slot.Shutdown();
        CHECK_FALSE(slot.Drained());
        SECTION("cancel pending delivery") {
            pending.Cancel();
        }
        SECTION("poll the retired provider") {
            const auto closed = pending.Poll(*current, fixture.request);
            REQUIRE(closed.HasError());
            CHECK(closed.ErrorValue().code.Value() == PageReadErrors::Closed.code.Value());
        }
        CHECK(slot.Drained());
    }
}  // namespace Horo::VirtualTexture
