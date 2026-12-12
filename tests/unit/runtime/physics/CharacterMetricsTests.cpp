#include "AllocationProbe.h"
#include "CharacterWorldTestHelpers.h"
#include "Horo/Physics/CharacterMetrics.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace Horo::Character {
    namespace {
        struct SweepProbe final {
            std::uint32_t calls{};

            static Result<CharacterSweepProbeResult> Sweep(void *context, const CharacterSweepProbeRequest &) noexcept {
                ++static_cast<SweepProbe *>(context)->calls;
                return Result<CharacterSweepProbeResult>::Success({});
            }

            [[nodiscard]] CharacterPhysicsQueryContext Context(const CharacterWorldDescriptor &world, const std::uint64_t tick) noexcept {
                return {world.sceneGeneration,
                        world.identity,
                        world.physicsWorld,
                        this,
                        {},
                        world.collisionFilterGeneration,
                        world.originGeneration,
                        tick,
                        world.physicsSnapshotRevision,
                        Sweep};
            }
        };

        Result<CharacterMovementResult> FailMovement(void *, const CharacterMovementRequest &,
                                                     const CharacterTransformPublication &) noexcept {
            return Result<CharacterMovementResult>::Failure(MakeError(CharacterErrors::PlacementInvalid));
        }

        [[nodiscard]] Result<CharacterMetricBinding> OffBinding(const CharacterWorld &world) {
            const auto &settings = world.Settings().Values();
            return CharacterMetricBinding::Create(world.Descriptor().identity, world.Descriptor().sceneGeneration, 7,
                                                  {.maximumControllers = settings.capacities.maximumControllers,
                                                   .maximumQueriesPerTick = settings.work.maximumQueriesPerTick,
                                                   .maximumMovementIterations = settings.work.maximumMovementIterations,
                                                   .maximumContactsPerMovement = settings.work.maximumContactsPerMovement},
                                                  Telemetry::MetricCollectionLevel::Off, {});
        }

        class MetricSink final : public Telemetry::ISink {
        public:
            void Export(const Telemetry::Record &, const Telemetry::InstrumentDescriptor *descriptor) override {
                const std::lock_guard lock{mutex_};
                descriptors_.push_back(*descriptor);
            }

            void Flush() override {}

            [[nodiscard]] std::vector<Telemetry::InstrumentDescriptor> Descriptors() const {
                const std::lock_guard lock{mutex_};
                return descriptors_;
            }

        private:
            mutable std::mutex mutex_;
            std::vector<Telemetry::InstrumentDescriptor> descriptors_;
        };

        struct RuntimeGuard final {
            ~RuntimeGuard() {
                static_cast<void>(Telemetry::Runtime::Shutdown());
            }
        };
    }  // namespace

    TEST_CASE("Character capture counts actual sweep work and phase timing without tick allocation", "[physics][character][metrics]") {
        auto active = TestDetail::SpawnedActiveWorldWithController();
        auto &world = *active.world;
        SweepProbe probe;
        CharacterMetricCapture capture;
        auto input = TestDetail::FixedTick(1);
        input.query = probe.Context(world.Descriptor(), 1);
        input.metrics = &capture;
        auto movement = TestDetail::Movement(active.controller, 1, 1);
        movement.desiredVelocityMetersPerSecond = Math::Vec3{1, 0, 0};
        REQUIRE(world.QueueMovementCommand(movement).HasValue());

        const auto allocationsBefore = Tests::AllocationProbe::Count();
        const auto advanced = world.AdvanceFixedTick(input);
        const auto allocationsAfter = Tests::AllocationProbe::Count();
        REQUIRE(advanced.HasValue());
        REQUIRE(allocationsAfter == allocationsBefore);
        CHECK(capture.snapshot.world == world.Descriptor().identity);
        CHECK(capture.snapshot.tick == 1);
        CHECK(capture.snapshot.publicationRevision == world.PublishedTick().publicationRevision);
        CHECK(capture.snapshot.activeControllers == 1);
        CHECK(capture.snapshot.queries == probe.calls);
        CHECK(capture.snapshot.queries == 4);
        CHECK(capture.snapshot.movementIterations == 2);
        CHECK(capture.snapshot.contacts == 0);
        CHECK_FALSE(capture.snapshot.failed);
        for (std::size_t index{}; index < capture.snapshot.phaseCompleted.size(); ++index) {
            CHECK(capture.snapshot.phaseCompleted[index]);
            CHECK(capture.snapshot.phaseSeconds[index] >= 0.0);
        }
    }

    TEST_CASE("Rejected nested Character ticks cannot erase the active attempt's metrics", "[physics][character][metrics][reentrant]") {
        struct NestedTick final {
            CharacterWorld &world;
            CharacterFixedTickInput &input;
            CharacterTickPhase trigger{CharacterTickPhase::FreezeCommands};
            bool rejected{};

            static void Observe(void *context, CharacterTickPhase phase, std::uint64_t) noexcept {
                auto &nested = *static_cast<NestedTick *>(context);
                if (phase != nested.trigger)
                    return;
                const auto attempt = nested.world.AdvanceFixedTick(nested.input);
                nested.rejected = attempt.HasError() && attempt.ErrorValue().code.Value() == CharacterErrors::InvalidState.code.Value();
            }
        };

        auto active = TestDetail::SpawnedActiveWorldWithController();
        auto &world = *active.world;
        auto binding = OffBinding(world).Value();
        CharacterMetricCapture capture;
        auto input = TestDetail::FixedTick(1);
        NestedTick nested{world, input};
        input.metrics = &capture;
        input.observer = {.context = &nested, .phase = NestedTick::Observe};
        SweepProbe probe;
        auto movement = TestDetail::Movement(active.controller, 1, 1);
        movement.desiredVelocityMetersPerSecond = Math::Vec3{1, 0, 0};
        REQUIRE(world.QueueMovementCommand(movement).HasValue());

        SECTION("A completed attempt retains the full work and publication evidence") {
            nested.trigger = CharacterTickPhase::PublishCompletedTick;
            input.query = probe.Context(world.Descriptor(), 1);
            REQUIRE(world.AdvanceFixedTick(input).HasValue());
            CHECK_FALSE(capture.snapshot.failed);
            CHECK(capture.snapshot.publicationRevision == world.PublishedTick().publicationRevision);
            CHECK(capture.snapshot.queries == probe.calls);
            CHECK(capture.snapshot.queries > 0);
        }
        SECTION("A failed attempt retains the reached phases and no publication") {
            input.observer.movementResult = FailMovement;
            TestDetail::RequireError(world.AdvanceFixedTick(input), CharacterErrors::PlacementInvalid);
            CHECK(capture.snapshot.failed);
            CHECK(capture.snapshot.publicationRevision == 0);
            CHECK_FALSE(capture.snapshot.phaseCompleted[1]);
        }
        REQUIRE(nested.rejected);
        CHECK(capture.snapshot.world == world.Descriptor().identity);
        CHECK(capture.snapshot.sceneGeneration == world.Descriptor().sceneGeneration);
        CHECK(capture.snapshot.tick == 1);
        CHECK(capture.snapshot.activeControllers == 1);
        CHECK(capture.snapshot.phaseCompleted[0]);
        REQUIRE(binding.Publish(capture.snapshot, 7).HasValue());

        input.tick = 0;
        TestDetail::RequireError(world.AdvanceFixedTick(input), CharacterErrors::CommandOrderInvalid);
        CHECK_FALSE(capture.snapshot.world.IsValid());
        CHECK(capture.snapshot.tick == 0);
    }

    TEST_CASE("Character capture marks failed attempts and binding rejects stale or malformed publication",
              "[physics][character][metrics]") {
        auto active = TestDetail::SpawnedActiveWorldWithController();
        auto &world = *active.world;
        auto created = OffBinding(world);
        REQUIRE(created.HasValue());
        auto binding = std::move(created).Value();
        CharacterMetricCapture capture;
        auto first = TestDetail::FixedTick(1);
        first.metrics = &capture;
        REQUIRE(world.AdvanceFixedTick(first).HasValue());
        REQUIRE(binding.Publish(capture.snapshot, 7).HasValue());
        REQUIRE(binding.Publish(capture.snapshot, 7).HasError());

        REQUIRE(world.QueueMovementCommand(TestDetail::Movement(active.controller, 2, 1)).HasValue());
        const CharacterTickObserver observer{.movementResult = FailMovement};
        auto second = TestDetail::FixedTick(2, observer);
        second.metrics = &capture;
        REQUIRE(world.AdvanceFixedTick(second).HasError());
        CHECK(capture.snapshot.failed);
        CHECK(capture.snapshot.publicationRevision == 0);
        CHECK(capture.snapshot.phaseCompleted[0]);
        CHECK_FALSE(capture.snapshot.phaseCompleted[1]);
        REQUIRE(binding.Publish(capture.snapshot, 7).HasValue());

        auto malformed = capture.snapshot;
        malformed.tick = 3;
        malformed.queries = world.Settings().Values().work.maximumQueriesPerTick + 1;
        REQUIRE(binding.Publish(malformed, 7).HasError());
        REQUIRE(binding.Publish(malformed, 6).HasError());
        REQUIRE(binding.Close().HasValue());
        REQUIRE(binding.Publish(malformed, 7).HasError());
    }

    TEST_CASE("Character metrics bound movement and contact totals by active controllers", "[physics][character][metrics][pressure]") {
        auto active = TestDetail::ActiveWorldWithControllers();
        auto &world = *active.world;
        auto binding = OffBinding(world).Value();
        const auto &work = world.Settings().Values().work;
        CharacterMetricSnapshot snapshot{.world = world.Descriptor().identity,
                                         .sceneGeneration = world.Descriptor().sceneGeneration,
                                         .tick = 1,
                                         .publicationRevision = 1,
                                         .activeControllers = 1,
                                         .queries = work.maximumQueriesPerTick,
                                         .movementIterations = work.maximumMovementIterations,
                                         .contacts = work.maximumContactsPerMovement,
                                         .phaseCompleted = {true, true, true}};
        auto excessive = snapshot;
        ++excessive.movementIterations;
        TestDetail::RequireError(binding.Publish(excessive, 7), CharacterErrors::DescriptorInvalid);
        excessive = snapshot;
        ++excessive.contacts;
        TestDetail::RequireError(binding.Publish(excessive, 7), CharacterErrors::DescriptorInvalid);
        REQUIRE(binding.Publish(snapshot, 7).HasValue());
    }

    TEST_CASE("Many-controller fixed ticks enforce aggregate query capacity without partial publication",
              "[physics][character][metrics][pressure]") {
        constexpr std::uint32_t count = 64;
        constexpr std::uint32_t queries = 4 * count;
        for (const bool shortBudget : {false, true}) {
            CAPTURE(shortBudget);
            CharacterWorldSettingsDescriptor settings;
            settings.capacities.maximumControllers = count;
            settings.capacities.maximumQueuedCommands = count;
            settings.capacities.maximumQueuedQueries = queries;
            settings.capacities.maximumRetainedContacts = count;
            settings.work.maximumCommandsPerTick = count;
            settings.work.maximumContactsPerMovement = 1;
            settings.work.maximumMovementIterations = 2;
            settings.work.maximumQueriesPerTick = shortBudget ? queries - 1 : queries;
            settings.work.scratchBytes = 1024;
            auto world = CharacterWorld::Prepare(TestDetail::WorldDescriptor(), CharacterWorldSettings::Capture(settings).Value()).Value();
            auto descriptor = TestDetail::ControllerDescriptor(world->Descriptor());
            descriptor.maximumContacts = 1;
            std::array<CharacterControllerHandle, count> controllers{};
            for (auto &handle : controllers)
                handle = world->CreateController(descriptor).Value();
            TestDetail::RequireError(world->CreateController(descriptor), CharacterErrors::CapacityExceeded);
            REQUIRE(world->Activate().HasValue());
            for (const auto &handle : controllers) {
                TestDetail::OverlapProbe placement;
                REQUIRE(world->SpawnController(handle, placement.Context(world->Descriptor())).HasValue());
            }

            auto binding = OffBinding(*world).Value();
            for (std::uint64_t tick = 1; tick <= 16; ++tick) {
                CAPTURE(tick);
                SweepProbe probe;
                CharacterMetricCapture capture;
                auto input = TestDetail::FixedTick(tick);
                input.metrics = &capture;
                input.query = probe.Context(world->Descriptor(), tick);
                for (const auto &handle : controllers) {
                    auto command = TestDetail::Movement(handle, tick, tick);
                    command.desiredVelocityMetersPerSecond = Math::Vec3{1, 0, 0};
                    REQUIRE(world->QueueMovementCommand(command).Value().status == CharacterCommandAdmissionStatus::Deferred);
                }
                const auto extra = TestDetail::Movement(controllers.back(), tick + 1, tick + 1);
                REQUIRE(world->QueueMovementCommand(extra).Value().status == CharacterCommandAdmissionStatus::RejectedFull);
                const auto previous = world->PublishedTick();
                const auto before = Tests::AllocationProbe::Count();
                const auto advanced = world->AdvanceFixedTick(input);
                const auto after = Tests::AllocationProbe::Count();
                const auto &sample = capture.snapshot;
                REQUIRE(sample.activeControllers == count);
                REQUIRE(sample.queries == settings.work.maximumQueriesPerTick);
                REQUIRE(sample.queries == probe.calls);
                REQUIRE(sample.movementIterations == 2 * count);
                REQUIRE(sample.overflows == tick);
                REQUIRE(binding.Publish(sample, 7).HasValue());
                if (shortBudget) {
                    TestDetail::RequireError(advanced, CharacterErrors::CapacityExceeded);
                    REQUIRE(sample.failed);
                    REQUIRE(world->PublishedTick().publicationRevision == previous.publicationRevision);
                    for (const auto &handle : controllers)
                        REQUIRE_FALSE(world->ControllerLocomotionSnapshot(handle).HasValue());
                    break;
                }
                REQUIRE(advanced.HasValue());
                REQUIRE(after == before);
                REQUIRE(world->TickStatistics().pendingCommands == 0);
                for (const auto duration : sample.phaseSeconds)
                    REQUIRE(duration < 1.0);
                for (const auto &handle : controllers)
                    REQUIRE(world->ControllerLocomotionSnapshot(handle).Value().tick == tick);
            }
        }
    }

    TEST_CASE("Character telemetry prebinds bounded subsystem series outside the tick", "[physics][character][metrics]") {
        static_cast<void>(Telemetry::Runtime::Shutdown());
        const RuntimeGuard runtimeGuard;
        auto sink = std::make_shared<MetricSink>();
        REQUIRE(Telemetry::Runtime::Initialize({.queueCapacity = 128, .metricCollectionLevel = Telemetry::MetricCollectionLevel::Detailed},
                                               sink));
        auto active = TestDetail::ActiveWorldWithControllers();
        const auto &world = *active.world;
        const auto &settings = world.Settings().Values();
        auto handles = RegisterCharacterMetricHandles(Telemetry::MetricCollectionLevel::Detailed);
        for (const auto &handle : handles.counts)
            REQUIRE(static_cast<bool>(handle));
        for (const auto &handle : handles.events)
            REQUIRE(static_cast<bool>(handle));
        for (const auto &handle : handles.phaseDurations)
            REQUIRE(static_cast<bool>(handle));
        auto created = CharacterMetricBinding::Create(world.Descriptor().identity, world.Descriptor().sceneGeneration, 9,
                                                      {.maximumControllers = settings.capacities.maximumControllers,
                                                       .maximumQueriesPerTick = settings.work.maximumQueriesPerTick,
                                                       .maximumMovementIterations = settings.work.maximumMovementIterations,
                                                       .maximumContactsPerMovement = settings.work.maximumContactsPerMovement},
                                                      Telemetry::MetricCollectionLevel::Detailed, std::move(handles));
        REQUIRE(created.HasValue());
        auto binding = std::move(created).Value();
        CharacterMetricSnapshot snapshot{.world = world.Descriptor().identity,
                                         .sceneGeneration = world.Descriptor().sceneGeneration,
                                         .tick = 1,
                                         .publicationRevision = 1,
                                         .activeControllers = 1,
                                         .queries = 2,
                                         .movementIterations = 1,
                                         .overflows = 3,
                                         .phaseSeconds = {0.001, 0.002, 0.003},
                                         .phaseCompleted = {true, true, true}};
        const auto before = Telemetry::Runtime::GetStatistics();
        REQUIRE(binding.Publish(snapshot, 9).HasValue());
        REQUIRE(Telemetry::Runtime::Flush(std::chrono::seconds{2}));
        const auto after = Telemetry::Runtime::GetStatistics();
        const auto descriptors = sink->Descriptors();
        // The real-time queue deliberately drops records on contention; prebinding
        // is independent of whether the dispatcher accepts every observation.
        CHECK(after.acceptedRecords - before.acceptedRecords + after.droppedRecords - before.droppedRecords == 8);
        REQUIRE(descriptors.size() == after.acceptedRecords - before.acceptedRecords);
        for (const auto &descriptor : descriptors)
            CHECK(descriptor.subsystem == "character");
        REQUIRE(binding.Close().HasValue());
    }
}  // namespace Horo::Character
