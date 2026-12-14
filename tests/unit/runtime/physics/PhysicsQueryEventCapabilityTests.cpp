#include "AllocationProbe.h"
#include "Horo/Physics/PhysicsWorld.h"
#include "PhysicsTestUtils.h"

#include <algorithm>
#include <array>
#include <barrier>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace Horo::Physics {
#if HORO_TEST_PHYSICS_NATIVE
    namespace {
        [[nodiscard]] PhysicsEventReadCommand EventsAt(const PhysicsQueryEventCapability &capability, const PhysicsPublishedTick tick,
                                                       const std::uint32_t limit = 1) {
            return {.identity = capability.Identity(),
                    .completedTick = tick.eventTick,
                    .publicationRevision = tick.publicationRevision,
                    .maximumRecords = limit};
        }

        [[nodiscard]] PhysicsQueryCommand RayAt(const PhysicsQueryEventCapability &capability, const PhysicsPublishedTick tick) {
            PhysicsQueryDescriptor descriptor;
            descriptor.world = capability.Identity().world;
            descriptor.sceneGeneration = 7;
            descriptor.geometry = PhysicsRayQuery{.maximumDistanceMeters = 10};
            descriptor.filter.channel = PhysicsQueryChannelId::Parse("12345678-1234-4234-8234-123456789abc").Value();
            return {.identity = capability.Identity(), .expectedPublicationRevision = tick.publicationRevision, .descriptor = descriptor};
        }

        struct CallbackProbe final {
            const PhysicsQueryEventCapability *capability{};
            bool rejected{};
        };

        void ReadDuringTick(void *context, const PhysicsTickPhase, const std::uint64_t) noexcept {
            auto &probe = *static_cast<CallbackProbe *>(context);
            std::array<PhysicsEventRecord, 1> records{};
            const auto read = probe.capability->ReadEvents({.identity = probe.capability->Identity(),
                                                            .completedTick = 1,
                                                            .publicationRevision = 1,
                                                            .maximumRecords = 1},
                                                           records);
            probe.rejected = read.HasError() && read.ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value();
        }

        struct ActiveWorld final {
            std::unique_ptr<PhysicsRuntime> runtime;
            std::unique_ptr<PhysicsWorld> world;
        };

        [[nodiscard]] ActiveWorld MakeActiveWorld(const std::uint64_t worldId) {
            auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
            auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
            REQUIRE(world->Activate(PhysicsWorldId::Create(worldId).Value()).HasValue());
            return {std::move(runtime), std::move(world)};
        }

        void PublishTick(PhysicsWorld &world, const std::uint64_t simulationTick) {
            REQUIRE(world
                        .AdvanceFixedTick(
                            {.simulationTick = simulationTick, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                        .HasValue());
        }

        [[nodiscard]] auto CreateQueryFixture(PhysicsWorld &world, const float z) {
            return world
                .CreateQueryFixture({.shape = PhysicsBoxShape{{0.5F, 0.5F, 0.5F}},
                                     .pose = {.translation = {0, 0, z}, .rotation = Math::Quaternion::Identity()},
                                     .layer = CollisionLayerId::Parse("12345678-1234-4234-8234-123456789abc").Value(),
                                     .profile = CollisionProfileId::Parse("12345678-1234-4234-8234-123456789abd").Value(),
                                     .channel = PhysicsQueryChannelId::Parse("12345678-1234-4234-8234-123456789abc").Value()})
                .Value();
        }
    }  // namespace
#endif

    TEST_CASE("Null Physics cannot issue query/event access", "[physics][query-event-capability]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Null).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(50).Value()).HasValue());
        Test::RequireError(world->IssueQueryEventCapability(), PhysicsErrors::CapabilityUnavailable);
    }

#if HORO_TEST_PHYSICS_NATIVE
    TEST_CASE("Query/event capability validates access and published results", "[physics][query-event-capability]") {
        auto active = MakeActiveWorld(51);
        auto &world = *active.world;
        auto capability = world.IssueQueryEventCapability().Value();
        auto movable = world.IssueQueryEventCapability().Value();
        auto moved = std::move(movable);
        REQUIRE_FALSE(movable.Identity().world.IsValid());
        REQUIRE(movable.Identity().capabilityGeneration == 0);
        std::array<PhysicsEventRecord, 1> events{};
        std::array<PhysicsQueryHit, 1> hits{};
        Test::RequireError(movable.ReadEvents(EventsAt(movable, world.PublishedTick()), events), PhysicsErrors::CapabilityStale);
        Test::RequireError(movable.Submit(RayAt(movable, world.PublishedTick()), hits), PhysicsErrors::CapabilityStale);
        Test::RequireError(world.RevokeQueryEventCapability(movable), PhysicsErrors::CapabilityStale);
        REQUIRE(world.RevokeQueryEventCapability(moved).HasValue());
        Test::RequireError(capability.ReadEvents(EventsAt(capability, world.PublishedTick()), events),
                           PhysicsErrors::CapabilityUnavailable);
        Test::RequireError(capability.Submit(RayAt(capability, world.PublishedTick()), hits), PhysicsErrors::CapabilityUnavailable);
        Test::RequireError(capability.SubmitBatch(std::array{RayAt(capability, world.PublishedTick())}),
                           PhysicsErrors::CapabilityUnavailable);

        CallbackProbe probe{.capability = &capability};
        REQUIRE(world
                    .AdvanceFixedTick({.simulationTick = 1,
                                       .sceneGeneration = 7,
                                       .fixedDelta = Duration::FromNanoseconds(16'666'667),
                                       .observer = {.context = &probe, .phase = ReadDuringTick}})
                    .HasValue());
        REQUIRE(probe.rejected);
        const auto published = world.PublishedTick();
        REQUIRE(published.eventTick == 1);
        const auto read = capability.ReadEvents(EventsAt(capability, published), events);
        REQUIRE(read.HasValue());
        REQUIRE(read.Value().recordCount == 0);
        REQUIRE_FALSE(read.Value().truncated);
        REQUIRE(read.Value().omittedRecordCount == 0);
        REQUIRE(read.Value().droppedRecordCount == 0);
        const auto query = capability.Submit(RayAt(capability, published), hits);
        REQUIRE(query.HasValue());
        REQUIRE(query.Value().completedTick == 1);
        REQUIRE(query.Value().publicationRevision == published.publicationRevision);
    }

    TEST_CASE("Query/event capability rejects foreign identity and stale publication", "[physics][query-event-capability]") {
        auto active = MakeActiveWorld(51);
        auto &world = *active.world;
        auto capability = world.IssueQueryEventCapability().Value();
        auto copy = capability;
        PublishTick(world, 1);
        const auto published = world.PublishedTick();
        std::array<PhysicsEventRecord, 1> events{};
        std::array<PhysicsQueryHit, 1> hits{};

        auto foreign = EventsAt(capability, published);
        foreign.identity.world = PhysicsWorldId::Create(52).Value();
        Test::RequireError(capability.ReadEvents(foreign, events), PhysicsErrors::HandleWorldMismatch);
        foreign = EventsAt(capability, published);
        ++foreign.identity.capabilityGeneration;
        Test::RequireError(capability.ReadEvents(foreign, events), PhysicsErrors::CapabilityStale);
        foreign = EventsAt(capability, published);
        foreign.maximumRecords = 0;
        Test::RequireError(capability.ReadEvents(foreign, events), PhysicsErrors::CapacityExceeded);
        foreign.maximumRecords = world.Settings().Values().budgets.maximumEvents + 1;
        Test::RequireError(capability.ReadEvents(foreign, events), PhysicsErrors::CapacityExceeded);
        const BodyHandle foreignBody{PhysicsWorldId::Create(52).Value(), {1, 1}};
        Test::RequireError(capability.ReadEventsForBody(EventsAt(capability, published), foreignBody, events),
                           PhysicsErrors::HandleWorldMismatch);
        const BodyHandle sameWorld{capability.Identity().world, {1, 1}};
        Test::RequireError(capability.ReadEventsForBodies(EventsAt(capability, published), std::array{sameWorld, foreignBody}, events),
                           PhysicsErrors::HandleWorldMismatch);
        Test::RequireError(capability.ReadEventsForBodies(EventsAt(capability, published), {}, events), PhysicsErrors::CapacityExceeded);
        const std::array<BodyHandle, PhysicsQueryEventCapability::MaximumEventBodyFilter + 1> oversized{};
        Test::RequireError(capability.ReadEventsForBodies(EventsAt(capability, published), oversized, events),
                           PhysicsErrors::CapacityExceeded);
        auto foreignQuery = RayAt(capability, published);
        foreignQuery.descriptor.world = PhysicsWorldId::Create(52).Value();
        Test::RequireError(capability.Submit(foreignQuery, hits), PhysicsErrors::HandleWorldMismatch);

        PublishTick(world, 2);
        Test::RequireError(capability.ReadEvents(EventsAt(capability, published), events), PhysicsErrors::QuerySnapshotStale);
        Test::RequireError(capability.Submit(RayAt(capability, published), hits), PhysicsErrors::QuerySnapshotStale);
        REQUIRE(world.RevokeQueryEventCapability(capability).HasValue());
        Test::RequireError(copy.ReadEvents(EventsAt(copy, world.PublishedTick()), events), PhysicsErrors::CapabilityRevoked);
        Test::RequireError(copy.Submit(RayAt(copy, world.PublishedTick()), hits), PhysicsErrors::CapabilityRevoked);

        auto replacement = world.IssueQueryEventCapability().Value();
        REQUIRE(replacement.Identity().capabilityGeneration != capability.Identity().capabilityGeneration);
        REQUIRE(world.Reset().HasValue());
        Test::RequireError(replacement.ReadEvents(EventsAt(replacement, published), events), PhysicsErrors::CapabilityStale);
        REQUIRE(world.Activate(PhysicsWorldId::Create(53).Value()).HasValue());
        auto newCapability = world.IssueQueryEventCapability().Value();
        REQUIRE(newCapability.Identity().world != replacement.Identity().world);
        REQUIRE(world.UnloadScene().HasValue());
        active.world.reset();
        Test::RequireError(newCapability.ReadEvents(EventsAt(newCapability, published), events), PhysicsErrors::CapabilityStale);
    }

    TEST_CASE("Query/event capability admission is finite and shutdown invalidates retained copies", "[physics][query-event-capability]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(54).Value()).HasValue());
        std::vector<PhysicsQueryEventCapability> issued;
        issued.reserve(MaximumPhysicsQueryEventCapabilitiesPerWorld);
        for (std::uint32_t index = 0; index < MaximumPhysicsQueryEventCapabilitiesPerWorld; ++index)
            issued.push_back(world->IssueQueryEventCapability().Value());
        Test::RequireError(world->IssueQueryEventCapability(), PhysicsErrors::CapacityExceeded);
        REQUIRE(world->RevokeQueryEventCapability(issued.front()).HasValue());
        auto replacement = world->IssueQueryEventCapability();
        REQUIRE(replacement.HasValue());
        REQUIRE(replacement.Value().Identity().capabilityGeneration > issued.back().Identity().capabilityGeneration);
        world->Shutdown();
        world.reset();
        std::array<PhysicsEventRecord, 1> events{};
        Test::RequireError(issued.back().ReadEvents(EventsAt(issued.back(), {}), events), PhysicsErrors::CapabilityStale);
        Test::RequireError(replacement.Value().ReadEvents(EventsAt(replacement.Value(), {}), events), PhysicsErrors::CapabilityStale);
    }

    TEST_CASE("Withdrawing a full generation of module grants detaches retained clients before replacement",
              "[physics][query-event-capability][module]") {
        auto active = MakeActiveWorld(897);
        auto &world = *active.world;
        PublishTick(world, 1);
        const auto publication = world.PublishedTick();
        CancellationSource module;
        std::vector<PhysicsQueryEventCapability> grants;
        for (std::uint32_t i = 0; i < MaximumPhysicsQueryEventCapabilitiesPerWorld; ++i)
            grants.push_back(world.IssueQueryEventCapability(module.Token()).Value());
        Test::RequireError(world.IssueQueryEventCapability(), PhysicsErrors::CapacityExceeded);

        const auto retained = grants.front();
        const auto originalCommand = RayAt(retained, publication);
        module.RequestCancellation();
        Test::RequireError(world.IssueQueryEventCapability(module.Token()), PhysicsErrors::CapabilityRevoked);
        CancellationSource replacement;
        const auto current = world.IssueQueryEventCapability(replacement.Token()).Value();
        CHECK(current.Identity().capabilityGeneration > grants.back().Identity().capabilityGeneration);
        Test::RequireError(world.RevokeQueryEventCapability(retained), PhysicsErrors::CapabilityStale);
        std::array<PhysicsQueryHit, 1> hits{};
        Test::RequireError(retained.Submit(originalCommand, hits), PhysicsErrors::CapabilityRevoked);
        Test::RequireError(current.Submit(originalCommand, hits), PhysicsErrors::CapabilityStale);
        REQUIRE(current.Submit(RayAt(current, publication), hits).HasValue());
        world.Shutdown();
        active.world.reset();
        Test::RequireError(retained.Submit(originalCommand, hits), PhysicsErrors::CapabilityRevoked);
        Test::RequireError(current.Submit(RayAt(current, publication), hits), PhysicsErrors::CapabilityStale);
    }

    TEST_CASE("Query/event access rejects foreign threads", "[physics][query-event-capability]") {
        auto active = MakeActiveWorld(55);
        auto &world = *active.world;
        auto capability = world.IssueQueryEventCapability().Value();
        PublishTick(world, 1);
        const auto before = world.PublishedTick();
        std::array<PhysicsEventRecord, 1> events{};

        bool rejectedThread{};
        std::thread reader([&] {
            const auto read = capability.ReadEvents(EventsAt(capability, before), events);
            rejectedThread = read.HasError() && read.ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
        });
        reader.join();
        REQUIRE(rejectedThread);
    }

    TEST_CASE("Query/event access invalidates structural edits and unloaded fixtures", "[physics][query-event-capability]") {
        auto active = MakeActiveWorld(56);
        auto &world = *active.world;
        auto capability = world.IssueQueryEventCapability().Value();
        PublishTick(world, 1);
        const auto before = world.PublishedTick();
        std::array<PhysicsEventRecord, 1> events{};
        std::array<PhysicsQueryHit, 1> hits{};

        const auto fixture = CreateQueryFixture(world, -5);
        const auto admitted = world.PublishedTick();
        REQUIRE(admitted.publicationRevision > before.publicationRevision);
        REQUIRE(admitted.eventTick == 0);
        Test::RequireError(capability.Submit(RayAt(capability, before), hits), PhysicsErrors::QuerySnapshotStale);
        Test::RequireError(capability.ReadEvents(EventsAt(capability, before), events), PhysicsErrors::QuerySnapshotStale);
        const auto query = capability.Submit(RayAt(capability, admitted), hits);
        REQUIRE(query.HasValue());
        REQUIRE(query.Value().result.hitCount == 1);
        REQUIRE(hits[0].body == fixture.body);

        REQUIRE(world.DestroyQueryFixture(fixture).HasValue());
        const auto removed = world.PublishedTick();
        REQUIRE(removed.publicationRevision > admitted.publicationRevision);
        Test::RequireError(capability.Submit(RayAt(capability, admitted), hits), PhysicsErrors::QuerySnapshotStale);
        const auto empty = capability.Submit(RayAt(capability, removed), hits);
        REQUIRE(empty.HasValue());
        REQUIRE(empty.Value().result.hitCount == 0);
        Test::RequireError(world.DestroyQueryFixture(fixture), PhysicsErrors::HandleStale);
        REQUIRE(world.PublishedTick().publicationRevision == removed.publicationRevision);

        PublishTick(world, 2);
        const auto republished = world.PublishedTick();
        REQUIRE(republished.eventTick == 2);
        REQUIRE(republished.publicationRevision > removed.publicationRevision);
        REQUIRE(capability.ReadEvents(EventsAt(capability, republished), events).HasValue());

        REQUIRE(world.UnloadScene().HasValue());
        active.world.reset();
        Test::RequireError(capability.ReadEvents(EventsAt(capability, removed), events), PhysicsErrors::CapabilityStale);
        Test::RequireError(capability.Submit(RayAt(capability, removed), hits), PhysicsErrors::CapabilityStale);
    }

    TEST_CASE("Queued Physics queries publish ordered owned hits only after owner processing", "[physics][query-batch]") {
        auto active = MakeActiveWorld(56);
        auto &world = *active.world;
        const auto first = CreateQueryFixture(world, -5);
        const auto second = CreateQueryFixture(world, -8);
        PublishTick(world, 1);
        auto capability = world.IssueQueryEventCapability().Value();
        const auto publication = world.PublishedTick();
        std::array commands{RayAt(capability, publication), RayAt(capability, publication)};
        std::get<PhysicsRayQuery>(commands[0].descriptor.geometry).maximumDistanceMeters = 6;
        std::get<PhysicsRayQuery>(commands[1].descriptor.geometry).origin = {0, 0, -6};
        std::get<PhysicsRayQuery>(commands[1].descriptor.geometry).maximumDistanceMeters = 4;
        auto batch = capability.SubmitBatch(commands).Value();
        REQUIRE(batch.Poll().HasValue());
        REQUIRE_FALSE(batch.Poll().Value());
        Test::RequireError(capability.SubmitBatch(commands), PhysicsErrors::CapacityExceeded);
        bool foreignPumpRejected{};
        std::thread worker([&] {
            const auto result = world.ProcessQueryBatch();
            foreignPumpRejected =
                result.HasError() && result.ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
        });
        worker.join();
        REQUIRE(foreignPumpRejected);
        bool foreignSubmitRejected{};
        std::thread foreignSubmit([&] {
            const auto result = capability.SubmitBatch(commands);
            foreignSubmitRejected =
                result.HasError() && result.ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
        });
        foreignSubmit.join();
        REQUIRE(foreignSubmitRejected);
        REQUIRE(world.ProcessQueryBatch().HasValue());
        const auto result = batch.Poll();
        REQUIRE(result.HasValue());
        REQUIRE(result.Value());
        REQUIRE(result.Value()->entries.size() == 2);
        REQUIRE(result.Value()->entries[0].hits.size() == 1);
        REQUIRE(result.Value()->entries[1].hits.size() == 1);
        REQUIRE(result.Value()->entries[0].hits[0].body == first.body);
        REQUIRE(result.Value()->entries[1].hits[0].body == second.body);
        REQUIRE(result.Value()->entries[0].completion.publicationRevision == publication.publicationRevision);
        REQUIRE_FALSE(batch.Cancel());
        REQUIRE(batch.Poll().Value()->entries.size() == 2);
        REQUIRE(world.UnloadScene().HasValue());
        active.world.reset();
        REQUIRE(batch.Poll().Value()->entries[0].hits[0].body == first.body);
    }

    TEST_CASE("Queued Physics queries cancel and reject stale publications", "[physics][query-batch]") {
        auto active = MakeActiveWorld(57);
        auto &world = *active.world;
        PublishTick(world, 1);
        auto capability = world.IssueQueryEventCapability().Value();
        const auto publication = world.PublishedTick();
        std::array commands{RayAt(capability, publication), RayAt(capability, publication)};
        auto cancelled = capability.SubmitBatch(commands).Value();
        bool workerCancelled{};
        std::thread worker([&] {
            workerCancelled = cancelled.Cancel();
        });
        worker.join();
        REQUIRE(workerCancelled);
        Test::RequireError(cancelled.Poll(), PhysicsErrors::QueryCancelled);
        REQUIRE(world.ProcessQueryBatch().HasValue());
        REQUIRE_FALSE(cancelled.Cancel());

        auto stale = capability.SubmitBatch(commands).Value();
        PublishTick(world, 2);
        REQUIRE(world.ProcessQueryBatch().HasValue());
        Test::RequireError(stale.Poll(), PhysicsErrors::QuerySnapshotStale);
        Test::RequireError(capability.SubmitBatch(commands), PhysicsErrors::QuerySnapshotStale);

        auto structurallyStale = capability.SubmitBatch(std::array{RayAt(capability, world.PublishedTick())}).Value();
        (void)CreateQueryFixture(world, -5);
        REQUIRE(world.ProcessQueryBatch().HasValue());
        Test::RequireError(structurallyStale.Poll(), PhysicsErrors::QuerySnapshotStale);
    }

    TEST_CASE("Queued Physics queries bound hit capacity and retire pending results", "[physics][query-batch]") {
        auto active = MakeActiveWorld(59);
        auto &world = *active.world;
        PublishTick(world, 1);
        auto capability = world.IssueQueryEventCapability().Value();
        (void)CreateQueryFixture(world, -5);
        const auto current = world.PublishedTick();
        std::array commands{RayAt(capability, current), RayAt(capability, current)};
        auto multiHit = RayAt(capability, current);
        multiHit.descriptor.collection = PhysicsQueryCollection::All;
        multiHit.descriptor.maximumHitCount = MaximumPhysicsQueryHits;
        std::array acceptedHits{multiHit, multiHit, multiHit, multiHit};
        REQUIRE(acceptedHits.size() * MaximumPhysicsQueryHits == MaximumPhysicsQueryBatchHits);
        auto accepted = capability.SubmitBatch(acceptedHits).Value();
        REQUIRE(world.ProcessQueryBatch().HasValue());
        REQUIRE(accepted.Poll().HasValue());
        REQUIRE(accepted.Poll().Value()->entries.size() == acceptedHits.size());
        std::array tooManyHits{multiHit, multiHit, multiHit, multiHit, multiHit};
        Test::RequireError(capability.SubmitBatch(tooManyHits), PhysicsErrors::CapacityExceeded);
        const std::vector<PhysicsQueryCommand> tooManyQueries(world.Settings().Values().budgets.maximumQueriesPerTick + 1,
                                                              RayAt(capability, current));
        Test::RequireError(capability.SubmitBatch(tooManyQueries), PhysicsErrors::CapacityExceeded);
        std::array<PhysicsQueryCommand, 0> empty{};
        Test::RequireError(capability.SubmitBatch(empty), PhysicsErrors::CapacityExceeded);

        auto retired = capability.SubmitBatch(commands).Value();
        REQUIRE(world.Reset().HasValue());
        Test::RequireError(retired.Poll(), PhysicsErrors::CapabilityStale);
        REQUIRE(world.ProcessQueryBatch().HasValue());
    }

    TEST_CASE("Pending query batches honor the revocation fence without polling", "[physics][query-batch][qualification]") {
        auto active = MakeActiveWorld(60);
        auto &world = *active.world;
        PublishTick(world, 1);
        CancellationSource lifetime;
        const auto capability = world.IssueQueryEventCapability(lifetime.Token()).Value();
        const auto publication = world.PublishedTick();
        CAPTURE(capability.Identity().world.Value(), publication.publicationRevision);
        const auto batch = capability.SubmitBatch(std::array{RayAt(capability, publication)}).Value();

        SECTION("A revoked batch no longer occupies the world's pending slot") {
            lifetime.RequestCancellation();
            const auto next = world.IssueQueryEventCapability().Value();
            const auto replacement = next.SubmitBatch(std::array{RayAt(next, publication)});
            REQUIRE(replacement.HasValue());
            REQUIRE(world.ProcessQueryBatch().HasValue());
            REQUIRE(replacement.Value().Poll().Value());
        }
        SECTION("Handle cancellation cannot replace prior revocation") {
            lifetime.RequestCancellation();
            REQUIRE_FALSE(batch.Cancel());
        }
        SECTION("Unload cannot replace prior revocation") {
            lifetime.RequestCancellation();
            REQUIRE(world.UnloadScene().HasValue());
            active.world.reset();
        }
        SECTION("A committed cancellation survives later revocation") {
            REQUIRE(batch.Cancel());
            lifetime.RequestCancellation();
            Test::RequireError(batch.Poll(), PhysicsErrors::QueryCancelled);
            return;
        }
        Test::RequireError(batch.Poll(), PhysicsErrors::CapabilityRevoked);
    }

    TEST_CASE("Concurrent batch readers retain completed hits across scene unload", "[physics][query-batch][qualification]") {
        auto active = MakeActiveWorld(61);
        auto &world = *active.world;
        const auto fixture = CreateQueryFixture(world, -5);
        PublishTick(world, 1);
        const auto capability = world.IssueQueryEventCapability().Value();
        const auto commands = std::array{RayAt(capability, world.PublishedTick())};
        CAPTURE(capability.Identity().world.Value(), commands.front().expectedPublicationRevision);
        const auto completed = capability.SubmitBatch(commands).Value();
        REQUIRE(world.ProcessQueryBatch().HasValue());
        const auto expected = completed.Poll().Value();
        REQUIRE(expected);
        REQUIRE(expected->entries.size() == 1);
        REQUIRE(expected->entries.front().hits.size() == 1);
        const auto pending = capability.SubmitBatch(commands).Value();

        using PollResult = decltype(pending.Poll());

        struct Observations {
            PollResult during;
            PollResult retained;
            PollResult retired;
            PollResult after;
        };

        std::barrier sync{3};
        std::array<std::optional<Observations>, 2> observations{};
        const auto read = [&](const std::size_t reader) {
            sync.arrive_and_wait();
            const auto during = pending.Poll();
            const auto retained = completed.Poll();
            sync.arrive_and_wait();
            observations[reader] = Observations{during, retained, pending.Poll(), completed.Poll()};
        };
        std::thread first(read, 0);
        std::thread second(read, 1);
        sync.arrive_and_wait();
        const auto unloaded = world.UnloadScene();
        active.world.reset();
        sync.arrive_and_wait();
        first.join();
        second.join();
        REQUIRE(unloaded.HasValue());
        for (std::size_t reader = 0; reader < observations.size(); ++reader) {
            CAPTURE(reader);
            REQUIRE(observations[reader]);
            const auto &seen = *observations[reader];
            if (seen.during.HasValue())
                REQUIRE_FALSE(seen.during.Value());
            else
                Test::RequireError(seen.during, PhysicsErrors::CapabilityStale);
            REQUIRE(seen.retained.HasValue());
            REQUIRE(seen.retained.Value() == expected);
            Test::RequireError(seen.retired, PhysicsErrors::CapabilityStale);
            REQUIRE(seen.after.HasValue());
            REQUIRE(seen.after.Value() == expected);
            REQUIRE(seen.after.Value()->entries.front().hits.front().body == fixture.body);
        }
    }

    TEST_CASE("Queued filters order exact ties and reject overflow atomically", "[physics][query-batch][qualification]") {
        auto active = MakeActiveWorld(62);
        auto &world = *active.world;
        const auto first = CreateQueryFixture(world, -5);
        const auto second = CreateQueryFixture(world, -5);
        PublishTick(world, 1);
        CancellationSource lifetime;
        const auto capability = world.IssueQueryEventCapability(lifetime.Token()).Value();
        auto all = RayAt(capability, world.PublishedTick());
        CAPTURE(capability.Identity().world.Value(), all.expectedPublicationRevision);
        all.descriptor.collection = PhysicsQueryCollection::All;
        all.descriptor.maximumHitCount = 2;
        auto filtered = all;
        filtered.descriptor.filter.excludedBody = first.body;
        filtered.descriptor.maximumHitCount = 1;
        const auto batch = capability.SubmitBatch(std::array{filtered, all}).Value();
        REQUIRE(world.ProcessQueryBatch().HasValue());
        const auto result = batch.Poll().Value();
        REQUIRE(result);
        REQUIRE(result->entries.size() == 2);
        REQUIRE(result->entries[0].hits.size() == 1);
        REQUIRE(result->entries[0].hits[0].body == second.body);
        const auto &hits = result->entries[1].hits;
        REQUIRE(hits.size() == 2);
        REQUIRE(hits[0].distanceMeters == hits[1].distanceMeters);
        REQUIRE(hits[0].body == first.body);
        REQUIRE(hits[1].body == second.body);

        all.descriptor.maximumHitCount = 1;
        const auto overflow = capability.SubmitBatch(std::array{filtered, all}).Value();
        REQUIRE(world.ProcessQueryBatch().HasValue());
        lifetime.RequestCancellation();
        Test::RequireError(overflow.Poll(), PhysicsErrors::CapacityExceeded);
        REQUIRE(batch.Poll().Value() == result);
    }

    namespace {
        /** @brief Measures synchronous submission only, excluding Catch2 checks and owned batch storage. */
        struct MixedQuerySample final {
            std::chrono::nanoseconds elapsed{};
            std::chrono::nanoseconds slowest{};

            /** @brief Times a ray, sweep and overlap inside a single allocation probe. */
            auto Submit(const PhysicsQueryEventCapability &access, const std::array<PhysicsQueryCommand, 3> &commands,
                        std::array<PhysicsQueryHit, 3> &hits) {
                Tests::AllocationProbe::Measurement allocations;
                const auto measured = [&] {
                    const Tests::AllocationProbe::ScopedMeasurement probe;
                    const auto start = std::chrono::steady_clock::now();
                    const std::array results{access.Submit(commands[0], std::span{hits}.subspan(0, 1)),
                                             access.Submit(commands[1], std::span{hits}.subspan(1, 1)),
                                             access.Submit(commands[2], std::span{hits}.subspan(2, 1))};
                    const auto cost = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start);
                    allocations = probe.Snapshot();
                    elapsed += cost;
                    slowest = std::max(slowest, cost);
                    return results;
                }();
                CAPTURE(allocations.requestedBytes);
                REQUIRE(allocations.requests == 0);
                return measured;
            }
        };

        /** @brief Requires exact agreement between immediate and queued hits on a single publication. */
        void CheckMixedHits(const PhysicsPublishedTick &published, const PhysicsQueryFixture &target,
                            const std::array<Result<PhysicsQueryCompletion>, 3> &direct, const std::array<PhysicsQueryHit, 3> &hits,
                            const PhysicsQueryBatchCompletion &batch) {
            constexpr std::array distances{4.5F, 4.0F, 0.0F};
            for (std::size_t index{}; index < hits.size(); ++index) {
                CAPTURE(index);
                REQUIRE(direct[index].HasValue());
                REQUIRE(direct[index].Value().completedTick == published.completedTick);
                REQUIRE(direct[index].Value().publicationRevision == published.publicationRevision);
                REQUIRE(direct[index].Value().result.hitCount == 1);
                REQUIRE(hits[index].body == target.body);
                REQUIRE(hits[index].shape == target.shape);
                REQUIRE(std::abs(hits[index].distanceMeters - distances[index]) < 0.01F);
                const auto &entry = batch.entries[index];
                REQUIRE(entry.completion.completedTick == published.completedTick);
                REQUIRE(entry.completion.publicationRevision == published.publicationRevision);
                REQUIRE(entry.completion.result.hitCount == 1);
                REQUIRE(entry.hits.size() == 1);
                REQUIRE(entry.hits.front().body == target.body);
                REQUIRE(entry.hits.front().shape == target.shape);
                REQUIRE(entry.hits.front().distanceMeters == hits[index].distanceMeters);
            }
        }
    }  // namespace

    TEST_CASE("Native mixed queries retain exact hits and bounded work across fixed ticks and fixture replacement",
              "[physics][native][query-batch][mixed-gate]") {
        auto settings = Test::SmallWorldSettings().Values();
        settings.budgets.maximumQueries = 3;
        settings.budgets.maximumQueriesPerTick = 3;
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(PhysicsWorldSettings::Capture(settings).Value()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(9260).Value()).HasValue());
        const auto source = CreateQueryFixture(*world, 5);
        auto target = CreateQueryFixture(*world, -5);
        const auto access = world->IssueQueryEventCapability().Value();
        MixedQuerySample sample;
        constexpr std::uint64_t ticks = 120;
        for (std::uint64_t tick = 1; tick <= ticks; ++tick) {
            CAPTURE(access.Identity().world.Value(), tick);
            if (tick == 61) {
                const auto old = target;
                const auto obsolete = RayAt(access, world->PublishedTick());
                REQUIRE(world->DestroyQueryFixture(old).HasValue());
                target = CreateQueryFixture(*world, -5);
                REQUIRE(target.body != old.body);
                std::array<PhysicsQueryHit, 1> hits{};
                Test::RequireError(access.Submit(obsolete, hits), PhysicsErrors::QuerySnapshotStale);
            }
            PublishTick(*world, tick);
            const auto published = world->PublishedTick();
            REQUIRE(published.completedTick == tick);
            CAPTURE(published.publicationRevision, target.body.slot.index, target.body.slot.generation);
            const auto ray = RayAt(access, published);
            std::array commands{ray, ray, ray};
            commands[1].descriptor.geometry = PhysicsSweepQuery{source.shape, {}, {0, 0, -1}, 10};
            commands[2].descriptor.geometry = PhysicsOverlapQuery{source.shape, {{0, 0, -5}, {}}};
            std::array<PhysicsQueryHit, 3> hits{};
            const auto direct = sample.Submit(access, commands, hits);
            const auto submitted = access.SubmitBatch(commands);
            REQUIRE(submitted.HasValue());
            REQUIRE(world->ProcessQueryBatch().HasValue());
            const auto batch = submitted.Value().Poll();
            REQUIRE(batch.HasValue());
            REQUIRE(batch.Value());
            REQUIRE(batch.Value()->entries.size() == commands.size());
            Test::RequireError(access.SubmitBatch(std::array{ray}), PhysicsErrors::CapacityExceeded);
            CheckMixedHits(published, target, direct, hits, *batch.Value());
        }
        REQUIRE(world->UnloadScene().HasValue());
        std::cout << "PHYSICS_MIXED_QUERY commands=" << ticks * 3 << " immediate_ns=" << sample.elapsed.count()
                  << " max_triple_ns=" << sample.slowest.count() << '\n';
    }

    TEST_CASE("Revocation and shutdown terminate queued Physics batches without native retention", "[physics][query-batch]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(58).Value()).HasValue());
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
        auto capability = world->IssueQueryEventCapability().Value();
        auto command = RayAt(capability, world->PublishedTick());
        auto revoked = capability.SubmitBatch(std::span{&command, 1}).Value();
        REQUIRE(world->RevokeQueryEventCapability(capability).HasValue());
        Test::RequireError(revoked.Poll(), PhysicsErrors::CapabilityRevoked);
        REQUIRE(world->ProcessQueryBatch().HasValue());

        capability = world->IssueQueryEventCapability().Value();
        command = RayAt(capability, world->PublishedTick());
        auto stopped = capability.SubmitBatch(std::span{&command, 1}).Value();
        world->Shutdown();
        world.reset();
        runtime.reset();
        Test::RequireError(stopped.Poll(), PhysicsErrors::CapabilityStale);
        REQUIRE_FALSE(stopped.Cancel());
    }
#endif

    static_assert(std::is_copy_constructible_v<PhysicsQueryEventCapability>);
    static_assert(std::is_same_v<decltype(PhysicsQueryBatchEntry::hits)::value_type, PhysicsQueryHit>);
    static_assert(std::is_trivially_copyable_v<PhysicsEventRecord>);
}  // namespace Horo::Physics
