#include "AllocationProbe.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "Horo/Physics/PhysicsWorld.h"
#include "PhysicsTestUtils.h"
#include "canonical/runtime/CanonicalPhysicsRuntime.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <span>
#include <string_view>

namespace Horo::Physics {
    namespace {
        [[nodiscard]] PhysicsStructuralCommand Command(const std::uint64_t tick, const std::uint64_t world, const std::uint64_t scene,
                                                       const std::uint64_t target) {
            return {.order = {.simulationTick = tick,
                              .worldGeneration = world,
                              .sceneGeneration = scene,
                              .targetKind = PhysicsCommandTargetKind::Body,
                              .targetIdentity = target,
                              .commandKind = PhysicsStructuralCommandKind::Change,
                              .source = PhysicsCommandSourceId::Create(1).Value(),
                              .sourceSequence = 1}};
        }

        struct JobProbe final {
            std::atomic_uint32_t completed{};
            bool fail{};
        };

        Result<void> RunJob(void *context, const CancellationToken &) noexcept {
            auto &probe = *static_cast<JobProbe *>(context);
            probe.completed.fetch_add(1, std::memory_order_release);
            if (probe.fail)
                return Result<void>::Failure(MakeError(PhysicsErrors::InitializationFailed, "Qualification-injected job failure."));
            return Result<void>::Success();
        }
    }  // namespace

    TEST_CASE("Runtime generation issuance cannot alias an active or retired host identity",
              "[physics][qualification][headless][lifecycle][world-issuance]") {
        const auto verify = [](PhysicsRuntimeMode mode) {
            auto runtime = PhysicsRuntime::Create(mode).Value();
            auto host = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
            auto candidate = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
            const auto one = PhysicsWorldId::Create(1).Value();
            REQUIRE(host->Activate(one).HasValue());
            const auto automatic = runtime->IssueWorldIdentity().Value();
            CHECK(automatic != one);
            REQUIRE(candidate->Activate(automatic).HasValue());
            REQUIRE(host->Reset().HasValue());
            const auto future = PhysicsWorldId::Create(800).Value();
            REQUIRE(host->Activate(future).HasValue());
            REQUIRE(host->UnloadScene().HasValue());
            const auto next = runtime->IssueWorldIdentity().Value();
            CHECK(next.Value() == 801);
            REQUIRE(candidate->Reset().HasValue());
            REQUIRE(candidate->Activate(next).HasValue());
            if (mode == PhysicsRuntimeMode::Canonical)
                Test::RequireError(candidate->QueueStructuralCommand(Command(1, 800, 7, 1)), PhysicsErrors::CommandOrderInvalid);
        };
        SECTION("Null host") {
            verify(PhysicsRuntimeMode::Null);
        }
#if HORO_TEST_PHYSICS_NATIVE
        SECTION("Canonical host") {
            verify(PhysicsRuntimeMode::Canonical);
        }
#endif
    }

    TEST_CASE("The issuer must skip a host generation even after the last world is gone",
              "[physics][qualification][headless][lifecycle][world-issuance]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Null).Value();
        {
            auto retired = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
            REQUIRE(retired->Activate(PhysicsWorldId::Create(1).Value()).HasValue());
            REQUIRE(retired->UnloadScene().HasValue());
        }
        CHECK(runtime->IssueWorldIdentity().Value().Value() == 2);
    }

    TEST_CASE("Generation exhaustion is sticky and only a successful activation consumes the host generation",
              "[physics][qualification][headless][lifecycle][world-issuance]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Null).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        const auto last = PhysicsWorldId::Create(std::numeric_limits<std::uint64_t>::max()).Value();
        REQUIRE(world->Activate(runtime->IssueWorldIdentity().Value()).HasValue());
        Test::RequireError(world->Activate(last), PhysicsErrors::InvalidState);
        const auto reserved = runtime->IssueWorldIdentity().Value();
        CHECK(reserved.Value() == 2);
        REQUIRE(world->Reset().HasValue());
        REQUIRE(world->Activate(last).HasValue());
        Test::RequireError(runtime->IssueWorldIdentity(), PhysicsErrors::GenerationExhausted);
        REQUIRE(world->Reset().HasValue());
        REQUIRE(world->Activate(reserved).HasValue());
        Test::RequireError(runtime->IssueWorldIdentity(), PhysicsErrors::GenerationExhausted);
    }

    TEST_CASE("Physics null qualification preserves world isolation through reset and unload",
              "[physics][qualification][headless][lifecycle]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Null).Value();
        auto first = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        auto second = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(first->Activate(PhysicsWorldId::Create(301).Value()).HasValue());
        REQUIRE(second->Activate(PhysicsWorldId::Create(302).Value()).HasValue());

        REQUIRE(first->Reset().HasValue());
        REQUIRE_FALSE(first->Identity().IsValid());
        REQUIRE(first->LifecycleCause() == PhysicsWorldLifecycleCause::Reset);
        REQUIRE(second->State() == PhysicsWorldState::ActiveNull);
        REQUIRE(second->Identity() == PhysicsWorldId::Create(302).Value());

        REQUIRE(first->Activate(PhysicsWorldId::Create(303).Value()).HasValue());
        REQUIRE(first->UnloadScene().HasValue());
        REQUIRE(first->UnloadScene().HasValue());
        REQUIRE(second->State() == PhysicsWorldState::ActiveNull);
        REQUIRE_FALSE(second->LastFailure().has_value());
        second->Shutdown();
        second->Shutdown();
        runtime->Shutdown();
        runtime->Shutdown();
    }

#if HORO_TEST_PHYSICS_NATIVE
    namespace {
        constexpr auto FixedDelta = Duration::FromNanoseconds(16'666'667);

        /** @brief Bound optional long runs even when the host supplies a malformed test parameter. */
        [[nodiscard]] std::uint32_t SoakTicks() {
            const char *input = std::getenv("HORO_PHYSICS_SOAK_TICKS");
            if (!input)
                return 256;
            const std::string_view value(input);
            std::uint32_t ticks{};
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), ticks);
            REQUIRE(parsed.ec == std::errc{});
            REQUIRE(parsed.ptr == value.data() + value.size());
            REQUIRE(ticks >= 2);
            REQUIRE(ticks <= 1'000'000);
            return ticks;
        }

        /** @brief Fill one future frame in reverse sequence without consuming another tick's reservations. */
        void FillFrame(PhysicsWorld &world, const std::uint64_t tick) {
            const auto limit = world.Settings().Values().budgets.maximumCommandsPerTick;
            auto command = Command(tick, world.Identity().Value(), 7, 1);
            for (auto sequence = limit; sequence > 0; --sequence) {
                command.order.sourceSequence = sequence;
                command.order.targetIdentity = sequence;
                const auto queued = world.QueueStructuralCommand(command);
                REQUIRE(queued.HasValue());
                REQUIRE(queued.Value().status == PhysicsCommandAdmissionStatus::Deferred);
            }
            const auto depth = world.TickStatistics().pendingCommands;
            command.order.sourceSequence = limit + 1;
            command.order.targetIdentity = limit + 1;
            const auto extra = world.QueueStructuralCommand(command);
            REQUIRE(extra.HasValue());
            REQUIRE(extra.Value().status == PhysicsCommandAdmissionStatus::RejectedFull);
            REQUIRE(extra.Value().pendingCommands == depth);
            command.order.commandKind = PhysicsStructuralCommandKind::Destroy;
            const auto destruction = world.QueueStructuralCommand(command);
            REQUIRE(destruction.HasValue());
            REQUIRE(destruction.Value().status == PhysicsCommandAdmissionStatus::DestructionRetryRequired);
            REQUIRE(destruction.Value().pendingCommands == depth);
        }

        /** @brief Record only work inside the fixed tick, excluding Catch2 checks and fixture setup. */
        struct TickSample final {
            std::array<Tests::AllocationProbe::LiveAllocation, 128> storage{};
            std::size_t peakBytes{};
            std::chrono::nanoseconds slowest{};

            void Advance(PhysicsWorld &world, const std::uint64_t tick) {
                Tests::AllocationProbe::LiveMeasurement memory;
                const auto result = [&] {
                    Tests::AllocationProbe::ScopedLiveMeasurement scope(storage);
                    const auto begin = std::chrono::steady_clock::now();
                    auto advanced = world.AdvanceFixedTick({.simulationTick = tick, .sceneGeneration = 7, .fixedDelta = FixedDelta});
                    const auto elapsed = std::chrono::steady_clock::now() - begin;
                    slowest = std::max(slowest, std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed));
                    memory = scope.Snapshot();
                    return advanced;
                }();
                REQUIRE(result.HasValue());
                REQUIRE_FALSE(memory.incomplete);
                REQUIRE(memory.liveBytes == 0);
                peakBytes = std::max(peakBytes, memory.peakBytes);
            }
        };

        /** @brief Exercise resident capacity without generating accidental contacts. */
        BodyHandle FillResidents(PhysicsWorld &world) {
            const auto &capacity = world.Settings().Values().world.capacity;
            PhysicsBodyDescriptor body;
            body.shape = world.CreateSceneShape(PhysicsBoxShape{}).Value();
            body.motion = PhysicsMotionType::Dynamic;
            body.mass = PhysicsMass{};
            PhysicsConstraintDescriptor joint;
            joint.parameters = PhysicsFixedConstraint{};
            for (std::uint32_t index = 0; index < capacity.maximumBodies; ++index) {
                CAPTURE(index);
                body.pose.translation.x = static_cast<float>(index) * 2.0F;
                const auto admitted = world.CreateSceneBody({body});
                REQUIRE(admitted.HasValue());
                if (index < capacity.maximumConstraints) {
                    joint.first = {admitted.Value(), {}};
                    joint.second = PhysicsWorldAnchor{.frame = body.pose};
                    REQUIRE(world.CreateSceneConstraint(joint).HasValue());
                }
            }
            Test::RequireError(world.CreateSceneBody({body}), PhysicsErrors::CapacityExceeded);
            Test::RequireError(world.CreateSceneConstraint(joint), PhysicsErrors::CapacityExceeded);
            return joint.first.body;
        }
    }  // namespace

    TEST_CASE("Per-tick command pressure rejects excess work before ownership transfer and drains every frame",
              "[physics][pressure][qualification][tick]") {
        const auto ticks = SoakTicks();
        auto values = Test::SmallWorldSettings().Values();
        values.world.capacity = {64, 64, 8, 4096};
        values.world.gravity = {};
        values.budgets.maximumCommands = 34;
        values.budgets.maximumCommandsPerTick = 16;
        const auto settings = PhysicsWorldSettings::Capture(values).Value();
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(settings).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(924).Value()).HasValue());
        const auto retained = FillResidents(*world);
        TickSample sample;
        FillFrame(*world, 1);
        for (std::uint64_t tick = 1; tick <= ticks; ++tick) {
            CAPTURE(tick, ticks);
            if (tick < ticks)
                FillFrame(*world, tick + 1);
            sample.Advance(*world, tick);
            REQUIRE(world->PublishedTick().completedTick == tick);
            REQUIRE(world->PublishedTick().appliedCommands == values.budgets.maximumCommandsPerTick);
            REQUIRE(world->TickStatistics().pendingCommands == (tick == ticks ? 0U : values.budgets.maximumCommandsPerTick));
        }
        const auto stats = world->TickStatistics();
        REQUIRE(stats.admittedCommands == ticks * values.budgets.maximumCommandsPerTick);
        REQUIRE(stats.rejectedCommands == ticks * 2);
        REQUIRE(stats.destructionRetryCount == ticks);
        REQUIRE(stats.maximumCommandDepth == values.budgets.maximumCommandsPerTick * 2);
        REQUIRE(world->ReadSceneBodyReconciliation(retained).HasValue());
        REQUIRE(world->Reset().HasValue());
        REQUIRE(world->Activate(PhysicsWorldId::Create(925).Value()).HasValue());
        Test::RequireError(world->ReadSceneBodyReconciliation(retained), PhysicsErrors::HandleWorldMismatch);
        REQUIRE(world->TickStatistics().admittedCommands == 0);
        const auto begin = std::chrono::steady_clock::now();
        REQUIRE(world->UnloadScene().HasValue());
        world->Shutdown();
        runtime->Shutdown();
        const auto teardown = std::chrono::steady_clock::now() - begin;
        std::cout << "PHYSICS_PRESSURE ticks=" << ticks << " rejected=" << stats.rejectedCommands
                  << " max_tick_ns=" << sample.slowest.count() << " peak_tick_cpp_bytes=" << sample.peakBytes
                  << " teardown_ns=" << std::chrono::duration_cast<std::chrono::nanoseconds>(teardown).count() << '\n';
    }

    TEST_CASE("Full query batches retain their tick budget through cancellation and renew at publication",
              "[physics][pressure][query-batch]") {
        constexpr std::uint32_t limit = 128;
        auto settings = Test::SmallWorldSettings().Values();
        settings.budgets.maximumQueries = limit;
        settings.budgets.maximumQueriesPerTick = limit;
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(PhysicsWorldSettings::Capture(settings).Value()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(9241).Value()).HasValue());
        auto capability = world->IssueQueryEventCapability().Value();
        PhysicsQueryDescriptor ray{.world = world->Identity(), .sceneGeneration = 7, .geometry = PhysicsRayQuery{}};
        ray.filter.channel = PhysicsQueryChannelId::Parse("12345678-1234-4234-8234-123456789abc").Value();
        std::array<PhysicsQueryCommand, limit + 1> commands{};
        for (std::uint64_t tick = 1; tick <= 8; ++tick) {
            CAPTURE(tick);
            REQUIRE(world->AdvanceFixedTick({.simulationTick = tick, .sceneGeneration = 7, .fixedDelta = FixedDelta}).HasValue());
            commands.fill({.identity = capability.Identity(),
                           .expectedPublicationRevision = world->PublishedTick().publicationRevision,
                           .descriptor = ray});
            Test::RequireError(capability.SubmitBatch(commands), PhysicsErrors::CapacityExceeded);
            auto submitted = capability.SubmitBatch(std::span(commands).first(limit));
            REQUIRE(submitted.HasValue());
            auto &batch = submitted.Value();
            if (tick % 2 == 1) {
                REQUIRE(batch.Cancel());
                Test::RequireError(batch.Poll(), PhysicsErrors::QueryCancelled);
            } else {
                REQUIRE(world->ProcessQueryBatch().HasValue());
                const auto completed = batch.Poll();
                REQUIRE(completed.HasValue());
                REQUIRE(completed.Value());
                REQUIRE(completed.Value()->entries.size() == limit);
            }
            Test::RequireError(capability.SubmitBatch(std::span(commands).first(1)), PhysicsErrors::CapacityExceeded);
        }
    }

    TEST_CASE("A failed world storage reservation leaves no orphaned native ownership", "[physics][pressure][lifecycle][native]") {
        struct RuntimeLease final {
            Detail::CanonicalRuntimeHandle handle;

            ~RuntimeLease() {
                Detail::DestroyCanonicalRuntime(handle);
            }
        };

        const auto created = Detail::CreateCanonicalRuntime();
        REQUIRE(created.HasValue());
        const RuntimeLease runtime{created.Value()};
        const auto settings = Test::SmallWorldSettings();
        // Fail the owner allocation, both index tables and all five bounded world reservations.
        for (std::size_t failAt = 0; failAt < 8; ++failAt) {
            CAPTURE(failAt);
            std::array<Tests::AllocationProbe::LiveAllocation, 16> records{};
            Tests::AllocationProbe::LiveMeasurement usage;
            bool rejected{};
            {
                Tests::AllocationProbe::ScopedLiveMeasurement live{records};
                {
                    Tests::AllocationProbe::ScopedFailure injection{failAt};
                    auto world = Detail::CreateCanonicalWorld(runtime.handle, settings);
                    if (world.HasValue())
                        Detail::DestroyCanonicalWorld(world.Value());
                    else
                        rejected = world.ErrorValue().code.Value() == PhysicsErrors::CapacityExceeded.code.Value();
                }
                usage = live.Snapshot();
            }
            CHECK(rejected);
            CHECK_FALSE(usage.incomplete);
            CHECK(usage.liveBytes == 0);
            CHECK(usage.liveUsableBytes == 0);
            if (failAt != 0)
                CHECK(usage.peakBytes > 0);
            REQUIRE(Detail::InspectCanonicalResources(runtime.handle) == Detail::CanonicalResourceCounts{});

            // Reuse the exact runtime after each partial construction, before attempting the next failure.
            const auto retry = Detail::CreateCanonicalWorld(runtime.handle, settings);
            REQUIRE(retry.HasValue());
            const auto resources = Detail::InspectCanonicalResources(runtime.handle);
            const auto step = Detail::StepCanonicalWorld(retry.Value(), 1.0F / 60.0F, 1);
            Detail::DestroyCanonicalWorld(retry.Value());
            CHECK(resources == Detail::CanonicalResourceCounts{1, 1, 1, 1});
            CHECK(step.HasValue());
            REQUIRE(Detail::InspectCanonicalResources(runtime.handle) == Detail::CanonicalResourceCounts{});
        }
    }

    TEST_CASE("World allocation failure leaves the runtime able to admit the next owner", "[physics][pressure][lifecycle]") {
        const auto settings = Test::SmallWorldSettings();
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        for (std::uint64_t cycle = 1; cycle <= 8; ++cycle) {
            CAPTURE(cycle);
            const auto failed = [&] {
                Tests::AllocationProbe::ScopedFailure injection;
                return runtime->PrepareWorld(settings);
            }();
            Test::RequireError(failed, PhysicsErrors::CapacityExceeded);
            auto world = runtime->PrepareWorld(settings).Value();
            REQUIRE(world->Activate(PhysicsWorldId::Create(cycle).Value()).HasValue());
            REQUIRE(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = FixedDelta}).HasValue());
            REQUIRE(world->UnloadScene().HasValue());
            REQUIRE(world->State() == PhysicsWorldState::Destroyed);
        }
    }

    TEST_CASE("Physics canonical qualification isolates simultaneous worlds and destruction",
              "[physics][qualification][headless][lifecycle][tick]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto first = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        auto second = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(first->Activate(PhysicsWorldId::Create(311).Value()).HasValue());
        REQUIRE(second->Activate(PhysicsWorldId::Create(312).Value()).HasValue());
        constexpr Duration fixedDelta = Duration::FromNanoseconds(16'666'667);

        REQUIRE(first->QueueStructuralCommand(Command(1, 311, 41, 1)).HasValue());
        REQUIRE(second->QueueStructuralCommand(Command(1, 312, 42, 2)).HasValue());
        REQUIRE(first->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 41, .fixedDelta = fixedDelta}).HasValue());
        REQUIRE(second->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 42, .fixedDelta = fixedDelta}).HasValue());
        REQUIRE(first->PublishedTick().completedTick == 1);
        REQUIRE(second->PublishedTick().completedTick == 1);
        REQUIRE(first->PublishedTick().appliedCommands == 1);
        REQUIRE(second->PublishedTick().appliedCommands == 1);

        REQUIRE(first->UnloadScene().HasValue());
        REQUIRE(first->State() == PhysicsWorldState::Destroyed);
        REQUIRE(second->QueueStructuralCommand(Command(2, 312, 42, 3)).HasValue());
        REQUIRE(second->AdvanceFixedTick({.simulationTick = 2, .sceneGeneration = 42, .fixedDelta = fixedDelta}).HasValue());
        REQUIRE(second->PublishedTick().completedTick == 2);
        REQUIRE(second->TickStatistics().pendingCommands == 0);
        second->Shutdown();
        runtime->Shutdown();
    }

    TEST_CASE("Physics canonical qualification drains failures and repeated lifecycle loops",
              "[physics][qualification][headless][lifecycle][jobs]") {
        JobSystem jobs({.workerCount = 2, .maxQueuedJobs = 4});
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical, &jobs).Value();
        constexpr Duration fixedDelta = Duration::FromNanoseconds(16'666'667);

        for (std::uint64_t cycle = 0; cycle < 16; ++cycle) {
            auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
            const std::uint64_t firstGeneration = 400 + cycle * 2;
            const std::uint64_t secondGeneration = firstGeneration + 1;
            REQUIRE(world->Activate(PhysicsWorldId::Create(firstGeneration).Value()).HasValue());
            REQUIRE(world->QueueStructuralCommand(Command(1, firstGeneration, 51, cycle + 1)).HasValue());
            REQUIRE(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 51, .fixedDelta = fixedDelta}).HasValue());
            REQUIRE(world->Reset().HasValue());
            REQUIRE(world->PublishedTick().publicationRevision == 0);
            REQUIRE(world->TickStatistics().pendingCommands == 0);
            REQUIRE_FALSE(world->LastFailure().has_value());
            REQUIRE(world->Activate(PhysicsWorldId::Create(secondGeneration).Value()).HasValue());
            REQUIRE(world->UnloadScene().HasValue());
            REQUIRE(world->UnloadScene().HasValue());
        }

        auto failedWorld = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(failedWorld->Activate(PhysicsWorldId::Create(500).Value()).HasValue());
        JobProbe failure{.fail = true};
        const std::array batchJobs{PhysicsSolverJob{.context = &failure, .execute = RunJob}};
        const PhysicsSolverJobBatch batch{.jobs = batchJobs.data(),
                                          .jobCount = static_cast<std::uint32_t>(batchJobs.size()),
                                          .joinTimeout = Duration::FromMilliseconds(500)};
        const auto failed =
            failedWorld->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 52, .fixedDelta = fixedDelta, .solverJobs = batch});
        REQUIRE(failed.HasError());
        REQUIRE(failure.completed.load(std::memory_order_acquire) == 1);
        REQUIRE(failedWorld->State() == PhysicsWorldState::Failed);
        REQUIRE(failedWorld->PublishedTick().publicationRevision == 0);
        REQUIRE(failedWorld->LastFailure().has_value());
        REQUIRE(failedWorld->Reset().HasValue());
        REQUIRE_FALSE(failedWorld->LastFailure().has_value());
        REQUIRE(failedWorld->UnloadScene().HasValue());

        runtime->Shutdown();
        jobs.Shutdown(ShutdownPolicy::Cancel);
    }
#endif
}  // namespace Horo::Physics
