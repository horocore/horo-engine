#include "Horo/AI/AIScenePerceptionSource.h"
#include "PerceptionSightTestSupport.h"

#include <algorithm>
#include <array>
#include <catch2/generators/catch_generators.hpp>

namespace Horo::AI {
    namespace {
        using namespace SightTest;

        TEST_CASE("Sight retires observations when Gameplay revokes a live endpoint", "[unit][ai][sight][lifetime]") {
            SightScene scene;
            CancellationSource lifetime;
            auto listener = scene.spatial->Inputs().listeners.front();
            auto source = scene.spatial->Inputs().sources.front();
            const bool retireListener = GENERATE(true, false);
            CAPTURE(retireListener);
            if (retireListener)
                listener.ownerCancellation = lifetime.Token();
            else
                source.ownerCancellation = lifetime.Token();
            const auto view = scene.scene->View();
            const auto publication = scene.broadphase.Publish(view, ++scene.revision, std::span{&listener, 1}, std::span{&source, 1});
            REQUIRE(publication.HasValue());
            scene.spatial = publication.Value();
            PerceptionSight sight;
#if HORO_TEST_PHYSICS_NATIVE
            SightWorld physics;
            const auto frame = physics.Queue(sight, scene);
            const auto current = Publication(physics.capability, frame);
            SECTION("outstanding rays are cancelled") {
                REQUIRE(PerceptionSightTestAccess::Pending(sight));
            }
            SECTION("completed rays are discarded before consumption") {
                REQUIRE(physics.world->ProcessQueryBatch().HasValue());
            }
            SECTION("a previously visible result is withdrawn on a later read") {
                REQUIRE(physics.world->ProcessQueryBatch().HasValue());
                REQUIRE(sight.Poll(view, scene.revision, current).Value().observations[0].visible);
            }
#else
            const Physics::PhysicsQueryEventCapability unavailable;
            const auto frame = Frame(scene.listener);
            const auto current = Publication(unavailable, frame);
            PerceptionSightBudget budget{.simulationTick = 1};
            REQUIRE(sight.Begin(view, *scene.spatial, unavailable, frame, {}, budget).HasValue());
#endif
            lifetime.RequestCancellation();
            REQUIRE(scene.spatial->ReadAuthorization()->IsCurrent());
            REQUIRE(view.Get(scene.target).HasValue());
            REQUIRE(view.Get(scene.listener).HasValue());
            const auto retired = sight.Poll(view, scene.revision, current);
            REQUIRE(retired.HasValue());
            CHECK_FALSE(PerceptionSightTestAccess::Pending(sight));
            REQUIRE(retired.Value().count == 1);
            CHECK(retired.Value().observations[0].evidence == PerceptionSightEvidence::Stale);
            CHECK_FALSE(retired.Value().observations[0].visible);
        }

        TEST_CASE("Empty sight scans age memory only while the Gameplay listener is live", "[unit][ai][sight][lifetime]") {
            SightScene scene;
            CancellationSource lifetime;
            auto listener = scene.spatial->Inputs().listeners.front();
            listener.ownerCancellation = lifetime.Token();
            const auto view = scene.scene->View();
            const auto spatial = RequireFixtureValue(scene.broadphase.Publish(view, ++scene.revision, std::span{&listener, 1}, {}),
                                                     "publish a listener without sight candidates");
            const AgentHandle agent{AiRuntimeIncarnation::Create(9).Value(), {1, 1}};
            auto memory = RequireFixtureValue(AIPerceptionMemory::Create(77, agent), "create listener memory");
            const auto type = PerceptionListenerTypeId::Create(1).Value();
            const PerceptionMemoryKey key{type, SenseTypeIds::Sight, StimulusTypeIds::Visual, ProjectPerceptionSource(scene.target)};
            REQUIRE(memory.Observe({.key = key}, 1).HasValue());

            PerceptionSight sight;
            const Physics::PhysicsQueryEventCapability unavailable;
            PerceptionSightBudget budget{.simulationTick = 10'000};
            const auto result = RequireFixtureValue(sight.Begin(view, *spatial, unavailable, Frame(scene.listener), {}, budget),
                                                    "complete an empty sight scan");
            REQUIRE(result.count == 0);
            REQUIRE_FALSE(result.pending);
            SECTION("an active listener expires the old observation") {
                REQUIRE(StagePerceptionSightAtSensePoll(view, *spatial, result, type, memory).HasValue());
                CHECK(memory.StoredCount() == 0);
            }
            SECTION("retirement between capture and staging preserves the prior tick and observation") {
                lifetime.RequestCancellation();
                REQUIRE(view.Get(scene.listener).HasValue());
                REQUIRE(spatial->ReadAuthorization()->IsCurrent());
                const auto staged = StagePerceptionSightAtSensePoll(view, *spatial, result, type, memory);
                REQUIRE(staged.HasError());
                CHECK(staged.ErrorValue().code.Value() == AIErrors::PerceptionSpatialStale.code.Value());
                const auto prior = memory.Find(key, 1, PerceptionSceneLiveness(*scene.scene));
                REQUIRE(prior.HasValue());
                CHECK(prior.Value().has_value());
            }
        }

#if HORO_TEST_PHYSICS_NATIVE
        TEST_CASE("Sight batches canonical LOS and distinguishes overlap from blocking occlusion", "[unit][ai][sight][canonical]") {
            SightScene scene;
            SightWorld physics;
            (void)physics.Box(-2, Physics::PhysicsQueryFixtureResponse::Overlap);
            (void)physics.Box(-5);
            physics.Advance();
            PerceptionSight sight;
            auto result = physics.Sample(sight, scene);
            REQUIRE(result.count == 1);
            CHECK(result.observations[0].evidence == PerceptionSightEvidence::Occluded);
            CHECK_FALSE(result.observations[0].visible);
        }

        TEST_CASE("Sight gain loss hysteresis ignores budget gaps and repeated reads", "[unit][ai][sight][canonical]") {
            SightScene scene;
            SightWorld physics;
            PerceptionSight sight;
            PerceptionSightPolicy policy{.gainSamples = 2, .lossSamples = 2};
            CHECK_FALSE(physics.Sample(sight, scene, policy).observations[0].visible);
            physics.Advance();
            CHECK(physics.Sample(sight, scene, policy).observations[0].visible);
            physics.Advance();
            const auto gap = physics.Sample(sight, scene, policy, 0);
            CHECK(gap.observations[0].evidence == PerceptionSightEvidence::BudgetExhausted);
            CHECK(gap.observations[0].visible);
            (void)physics.Box(-5);
            physics.Advance();
            CHECK(physics.Sample(sight, scene, policy).observations[0].visible);
            const auto frame = physics.CurrentFrame(scene.listener);
            CHECK(sight.Poll(scene.scene->View(), scene.revision, Publication(physics.capability, frame)).Value().observations[0].visible);
            physics.Advance();
            CHECK_FALSE(physics.Sample(sight, scene, policy).observations[0].visible);
        }

        TEST_CASE("Sight unknown evidence breaks consecutive gain and loss confirmations", "[unit][ai][sight][canonical][fault]") {
            SightScene scene;
            SightWorld physics;
            PerceptionSight sight;
            const PerceptionSightPolicy policy{.gainSamples = 2, .lossSamples = 2};
            CHECK_FALSE(physics.Sample(sight, scene, policy).observations[0].visible);
            physics.Advance();
            SECTION("budget interrupts gain") {
                CHECK_FALSE(physics.Sample(sight, scene, policy, 0).observations[0].visible);
            }
            SECTION("truncation interrupts gain") {
                (void)physics.Queue(sight, scene, policy, 1);
                REQUIRE(physics.world->ProcessQueryBatch().HasValue());
                auto unknown = PerceptionSightTestAccess::Completion(sight);
                unknown.entries[0].completion.result.truncated = true;
                const auto result = PerceptionSightTestAccess::Consume(sight, unknown);
                REQUIRE(result.HasValue());
                CHECK_FALSE(result.Value().observations[0].visible);
            }
            physics.Advance();
            CHECK_FALSE(physics.Sample(sight, scene, policy).observations[0].visible);
            physics.Advance();
            REQUIRE(physics.Sample(sight, scene, policy).observations[0].visible);
            (void)physics.Box(-5);
            physics.Advance();
            REQUIRE(physics.Sample(sight, scene, policy).observations[0].visible);
            physics.Advance();
            CHECK(physics.Sample(sight, scene, policy, 0).observations[0].visible);
            physics.Advance();
            CHECK(physics.Sample(sight, scene, policy).observations[0].visible);
            physics.Advance();
            CHECK_FALSE(physics.Sample(sight, scene, policy).observations[0].visible);
        }

        TEST_CASE("Sight validates the whole batch before committing any clear visibility", "[unit][ai][sight][canonical][fault]") {
            SightScene scene;
            scene.Publish(Math::WorldCoordinate64::FromMillimeters(0, 0, -10'000), {}, true);
            SightWorld physics;
            PerceptionSight sight;
            (void)physics.Queue(sight, scene);
            REQUIRE(physics.world->ProcessQueryBatch().HasValue());
            auto completion = PerceptionSightTestAccess::Completion(sight);
            REQUIRE(completion.entries.size() == 2);
            REQUIRE(completion.entries[0].hits.empty());
            auto &second = completion.entries[1].completion;
            SECTION("the publication changed") {
                ++second.publicationRevision;
            }
            SECTION("the same publication reports two broadphase generations") {
                ++second.result.broadphaseSnapshotGeneration;
            }
            SECTION("the same publication reports two filter generations") {
                ++second.result.filterSchemaGeneration;
            }
            const auto consumed = PerceptionSightTestAccess::Consume(sight, completion);
            REQUIRE(consumed.HasError());
            CHECK(consumed.ErrorValue().code.Value() == Physics::PhysicsErrors::QuerySnapshotStale.code.Value());
            CHECK_FALSE(PerceptionSightTestAccess::Pending(sight));
            const auto failed = PerceptionSightTestAccess::Current(sight);
            for (std::size_t index = 0; index < failed.count; ++index) {
                CHECK_FALSE(failed.observations[index].visible);
                CHECK(failed.observations[index].evidence == PerceptionSightEvidence::Stale);
            }
        }

        TEST_CASE("Sight shared budget bounds rays and does not equate rejected admission with occlusion", "[unit][ai][sight][canonical]") {
            SightScene scene;
            scene.Publish(Math::WorldCoordinate64::FromMillimeters(0, 0, -10'000), {}, true);
            SightWorld physics;
            PerceptionSight sight;
            PerceptionSight competing;
            const auto frame = physics.CurrentFrame(scene.listener);
            PerceptionSightBudget budget{.simulationTick = physics.tick, .remainingRaycasts = 1};
            const auto first = sight.Begin(scene.scene->View(), *scene.spatial, physics.capability, frame, {}, budget);
            REQUIRE(first.HasValue());
            CHECK(budget.remainingRaycasts == 0);
            CHECK(first.Value().observations[1].evidence == PerceptionSightEvidence::BudgetExhausted);
            const auto denied = competing.Begin(scene.scene->View(), *scene.spatial, physics.capability, frame, {}, budget);
            REQUIRE(denied.HasValue());
            CHECK_FALSE(denied.Value().pending);
            CHECK(denied.Value().observations[0].evidence == PerceptionSightEvidence::BudgetExhausted);
            PerceptionSight queued;
            PerceptionSightBudget another{.simulationTick = physics.tick, .remainingRaycasts = 2};
            const auto capacity = queued.Begin(scene.scene->View(), *scene.spatial, physics.capability, frame, {}, another);
            REQUIRE(capacity.HasValue());
            CHECK_FALSE(capacity.Value().pending);
            CHECK(another.remainingRaycasts == 2);
            CHECK(capacity.Value().observations[0].evidence == PerceptionSightEvidence::BudgetExhausted);
        }

        TEST_CASE("Sight candidate and ray ceilings produce bounded deterministic diagnostics",
                  "[unit][ai][sight][canonical][qualification]") {
            SightScene scene;
            constexpr auto CandidateLimit = PerceptionSpatialLimits::CandidatesPerQuery;
            constexpr std::size_t RayBudget = 8;
            Runtime::SceneCommandBuffer add;
            std::array<PerceptionSpatialSource, CandidateLimit + 1> sources{};
            for (std::size_t index = 0; index < sources.size(); ++index)
                REQUIRE(add.Create({}).IsValid());
            const auto created = scene.scene->Commit(add);
            REQUIRE(created.HasValue());
            REQUIRE(created.Value().created.size() == sources.size());
            const auto point = Math::WorldCoordinate64::FromMillimeters(0, 0, -10'000);
            for (std::size_t index = 0; index < sources.size(); ++index) {
                sources[index] = {.entity = created.Value().created[index].entity,
                                  .position = point,
                                  .layers = 1,
                                  .senses = {SenseTypeIds::Sight},
                                  .senseCount = 1};
            }
            const PerceptionSpatialListener listener{.entity = scene.listener, .senses = {SenseTypeIds::Sight}, .senseCount = 1};
            const auto spatial = scene.broadphase.Publish(scene.scene->View(), ++scene.revision, std::span{&listener, 1}, sources);
            REQUIRE(spatial.HasValue());

            SightWorld physics;
            (void)physics.Box(-5);
            physics.Advance();
            PerceptionSight sight;
            const auto frame = physics.CurrentFrame(scene.listener);
            PerceptionSightBudget budget{.simulationTick = physics.tick, .remainingRaycasts = RayBudget};
            const auto queued = sight.Begin(scene.scene->View(), *spatial.Value(), physics.capability, frame, {}, budget);
            REQUIRE(queued.HasValue());
            REQUIRE(queued.Value().count == CandidateLimit);
            CHECK(queued.Value().candidatesTruncated);
            CHECK(budget.remainingRaycasts == 0);
            REQUIRE(physics.world->ProcessQueryBatch().HasValue());
            CHECK(PerceptionSightTestAccess::Completion(sight).entries.size() == RayBudget);

            const auto completed = sight.Poll(scene.scene->View(), scene.revision, Publication(physics.capability, frame));
            REQUIRE(completed.HasValue());
            REQUIRE(completed.Value().count == CandidateLimit);
            CHECK_FALSE(completed.Value().pending);
            CHECK(completed.Value().candidatesTruncated);
            const auto observations = std::span{completed.Value().observations}.first(completed.Value().count);
            CHECK(std::ranges::count(observations, PerceptionSightEvidence::Occluded, &PerceptionSightObservation::evidence) == RayBudget);
            CHECK(std::ranges::count(observations, PerceptionSightEvidence::BudgetExhausted, &PerceptionSightObservation::evidence) ==
                  CandidateLimit - RayBudget);
            CHECK(std::ranges::none_of(observations, &PerceptionSightObservation::visible));
        }

        TEST_CASE("Sight stale target completions cannot reveal a replacement entity", "[unit][ai][sight][canonical]") {
            SightScene scene;
            SightWorld physics;
            PerceptionSight sight;
            const auto frame = physics.CompletePending(sight, scene);
            const auto oldTarget = scene.target;
            Runtime::SceneCommandBuffer commands;
            commands.Destroy(oldTarget);
            REQUIRE(commands.Create({}).IsValid());
            const auto committed = scene.scene->Commit(commands);
            REQUIRE(committed.HasValue());
            REQUIRE(committed.Value().created.size() == 1);
            scene.target = committed.Value().created[0].entity;
            REQUIRE(scene.target != oldTarget);
            const auto old = sight.Poll(scene.scene->View(), scene.revision, Publication(physics.capability, frame));
            REQUIRE(old.HasValue());
            CHECK(old.Value().observations[0].source == oldTarget);
            CHECK(old.Value().observations[0].evidence == PerceptionSightEvidence::Stale);
            CHECK_FALSE(old.Value().observations[0].visible);
            scene.Publish();
            physics.Advance();
            const auto replacement = physics.Sample(sight, scene);
            CHECK(replacement.observations[0].source == scene.target);
            CHECK(replacement.observations[0].visible);
        }

        TEST_CASE("Sight cancels pending rays on endpoint retirement and reacquires a fresh generation", "[unit][ai][sight][canonical]") {
            SightScene scene;
            scene.Publish(Math::WorldCoordinate64::FromMillimeters(0, 0, -10'000), {}, true);
            SightWorld physics;
            PerceptionSight sight;
            const PerceptionSightPolicy policy{.gainSamples = 2};
            const auto frame = physics.Queue(sight, scene, policy);
            REQUIRE(PerceptionSightTestAccess::Pending(sight));
            const auto retained = scene.spatial;
            const auto oldTarget = scene.target;
            Runtime::SceneCommandBuffer unload;
            unload.Destroy(oldTarget);
            REQUIRE(scene.scene->Commit(unload).HasValue());
            const auto cancelled = sight.Poll(scene.scene->View(), scene.revision, Publication(physics.capability, frame));
            REQUIRE(cancelled.HasValue());
            CHECK_FALSE(PerceptionSightTestAccess::Pending(sight));
            REQUIRE(cancelled.Value().count == 2);
            for (std::size_t index = 0; index < cancelled.Value().count; ++index) {
                CHECK(cancelled.Value().observations[index].evidence == PerceptionSightEvidence::Stale);
                CHECK_FALSE(cancelled.Value().observations[index].visible);
            }

            const auto unloaded = scene.broadphase.Publish(scene.scene->View(), ++scene.revision, {}, {});
            REQUIRE(unloaded.HasValue());
            CHECK(unloaded.Value()->ListenerCount() == 0);
            CHECK(unloaded.Value()->SourceCount() == 0);
            CHECK_FALSE(retained->ReadAuthorization()->IsCurrent());
            REQUIRE(physics.world->ProcessQueryBatch().HasValue());

            Runtime::SceneCommandBuffer reload;
            REQUIRE(reload.Create({}).IsValid());
            const auto replacement = scene.scene->Commit(reload);
            REQUIRE(replacement.HasValue());
            REQUIRE(replacement.Value().created.size() == 1);
            scene.target = replacement.Value().created[0].entity;
            CHECK(scene.target != oldTarget);
            scene.Publish();
            physics.Advance();
            const auto first = physics.Sample(sight, scene, policy);
            REQUIRE(first.count == 1);
            CHECK(first.observations[0].source == scene.target);
            CHECK_FALSE(first.observations[0].visible);
            physics.Advance();
            CHECK(physics.Sample(sight, scene, policy).observations[0].visible);
        }

        TEST_CASE("Sight completion requires current spatial Physics and capability generations", "[unit][ai][sight][canonical]") {
            SightScene scene;
            SightWorld physics;
            PerceptionSight sight;
            const auto frame = physics.CompletePending(sight, scene);
            auto publication = Publication(physics.capability, frame);
            auto spatialRevision = scene.revision;
            SECTION("spatial replacement") {
                ++spatialRevision;
            }
            SECTION("Physics publication") {
                ++publication.publicationRevision;
            }
            SECTION("Physics scene") {
                ++publication.sceneGeneration;
            }
            SECTION("capability replacement") {
                ++publication.identity.capabilityGeneration;
            }
            SECTION("world replacement") {
                publication.identity.world = Physics::PhysicsWorldId::Create(52).Value();
            }
            SECTION("tick replacement") {
                ++publication.completedTick;
            }
            const auto stale = sight.Poll(scene.scene->View(), spatialRevision, publication);
            REQUIRE(stale.HasValue());
            CHECK_FALSE(stale.Value().pending);
            CHECK(stale.Value().count == 0);
            CHECK_FALSE(stale.Value().observations[0].source.IsValid());
        }

        TEST_CASE("Sight validates exact Physics authority before confirming a coincident source", "[unit][ai][sight][canonical][fault]") {
            SightScene scene;
            scene.Publish({});
            SightWorld physics;
            PerceptionSight sight;
            const auto view = scene.scene->View();
            const auto current = physics.CurrentFrame(scene.listener);
            auto attempted = current;
            auto capability = physics.capability;
            const ErrorCodeDescriptor *expected{};
            SECTION("current completed publication") {}
            SECTION("wrong completed tick with the same publication revision") {
                ++attempted.physicsCompletedTick;
                expected = &Physics::PhysicsErrors::QuerySnapshotStale;
            }
            SECTION("wrong publication revision with the same completed tick") {
                ++attempted.physicsPublicationRevision;
                expected = &Physics::PhysicsErrors::QuerySnapshotStale;
            }
            SECTION("no Physics capability") {
                capability = {};
                expected = &Physics::PhysicsErrors::CapabilityStale;
            }
            SECTION("retired capability with the same Physics world and publication") {
                REQUIRE(physics.world->RevokeQueryEventCapability(capability).HasValue());
                physics.capability = RequireFixtureValue(physics.world->IssueQueryEventCapability(), "replace retired sight access");
                REQUIRE(physics.capability.Identity().world == capability.Identity().world);
                REQUIRE(physics.capability.Identity().capabilityGeneration != capability.Identity().capabilityGeneration);
                expected = &Physics::PhysicsErrors::CapabilityRevoked;
            }
            PerceptionSightBudget budget{.simulationTick = physics.tick, .remainingRaycasts = 1};
            if (expected) {
                const auto proof = capability.ValidateQueryPublication(attempted.physicsSceneGeneration, attempted.physicsCompletedTick,
                                                                       attempted.physicsPublicationRevision);
                REQUIRE(proof.HasError());
                REQUIRE(proof.ErrorValue().code.Value() == expected->code.Value());
                const auto rejected = sight.Begin(view, *scene.spatial, capability, attempted, {}, budget);
                REQUIRE(rejected.HasError());
                CHECK(rejected.ErrorValue().code.Value() == expected->code.Value());
                CHECK(rejected.ErrorValue().domain.Value() == expected->domain.Value());
                CHECK(budget.remainingRaycasts == 1);
            }
            const auto visible = sight.Begin(view, *scene.spatial, physics.capability, current, {}, budget);
            REQUIRE(visible.HasValue());
            REQUIRE_FALSE(visible.Value().pending);
            REQUIRE(visible.Value().count == 1);
            CHECK(visible.Value().observations[0].source == scene.target);
            CHECK(visible.Value().observations[0].evidence == PerceptionSightEvidence::Clear);
            CHECK(visible.Value().observations[0].visible);
            CHECK(budget.remainingRaycasts == 1);
            const AgentHandle agent{AiRuntimeIncarnation::Create(9).Value(), {1, 1}};
            auto memory = RequireFixtureValue(AIPerceptionMemory::Create(77, agent), "create coincident sight memory");
            REQUIRE(
                StagePerceptionSightAtSensePoll(view, *scene.spatial, visible.Value(), PerceptionListenerTypeId::Create(1).Value(), memory)
                    .HasValue());
            CHECK(memory.StoredCount() == 1);
        }

        TEST_CASE("Sight hidden sources consume no rays and policy replacement removes pending payloads",
                  "[unit][ai][sight][canonical][filter]") {
            SightScene scene;
            SightWorld physics;
            PerceptionSight sight;
            const auto frame = physics.CompletePending(sight, scene);
            scene.visibility = PerceptionGameplayVisibility::Hidden;
            scene.Publish();
            const auto revoked = sight.Poll(scene.scene->View(), scene.revision, Publication(physics.capability, frame));
            REQUIRE(revoked.HasValue());
            CHECK(revoked.Value().count == 0);
            CHECK_FALSE(revoked.Value().observations[0].source.IsValid());
            physics.Advance();
            PerceptionSightBudget budget{physics.tick, 10};
            const auto filtered =
                sight.Begin(scene.scene->View(), *scene.spatial, physics.capability, physics.CurrentFrame(scene.listener), {}, budget);
            REQUIRE(filtered.HasValue());
            CHECK(filtered.Value().count == 0);
            CHECK_FALSE(filtered.Value().pending);
            CHECK(budget.remainingRaycasts == 10);
        }

        TEST_CASE("Sight rejects a replayed revision after the spatial owner revokes its publication", "[unit][ai][sight][canonical]") {
            SightScene scene;
            SightWorld physics;
            PerceptionSight sight;
            const auto revision = scene.revision;
            const auto frame = physics.CompletePending(sight, scene);
            scene.Publish();

            const auto revoked = sight.Poll(scene.scene->View(), revision, Publication(physics.capability, frame));
            REQUIRE(revoked.HasValue());
            CHECK_FALSE(PerceptionSightTestAccess::Pending(sight));
            CHECK(revoked.Value().count == 0);
            CHECK_FALSE(revoked.Value().observations.front().source.IsValid());
        }

        TEST_CASE("Sight reacquires after policy withdrawal and retains gains across position updates", "[unit][ai][sight][canonical]") {
            SightScene scene;
            SightWorld physics;
            PerceptionSight sight;
            const PerceptionSightPolicy policy{.gainSamples = 2};
            REQUIRE_FALSE(physics.Sample(sight, scene, policy).observations.front().visible);
            scene.Publish(Math::WorldCoordinate64::FromMillimeters(0, 0, -9'000));
            physics.Advance();
            REQUIRE(physics.Sample(sight, scene, policy).observations.front().visible);

            scene.visibility = PerceptionGameplayVisibility::Hidden;
            scene.Publish();
            scene.visibility = PerceptionGameplayVisibility::Everyone;
            scene.Publish();
            physics.Advance();
            CHECK_FALSE(physics.Sample(sight, scene, policy).observations.front().visible);
            physics.Advance();
            CHECK(physics.Sample(sight, scene, policy).observations.front().visible);
        }

        TEST_CASE("Sight staging cannot bind a result to another owner with the same revision", "[unit][ai][sight][canonical]") {
            SightScene scene;
            SightWorld physics;
            PerceptionSight sight;
            const auto result = physics.Sample(sight, scene);
            const AgentHandle agent{AiRuntimeIncarnation::Create(9).Value(), {1, 1}};
            auto memory = RequireFixtureValue(AIPerceptionMemory::Create(77, agent), "create listener memory");
            const auto listener = PerceptionListenerTypeId::Create(1).Value();
            const auto view = scene.scene->View();
            const auto inputs = scene.spatial->Inputs();
            PerceptionSpatialBroadphase other;
            const auto sameRevision =
                RequireFixtureValue(other.Publish(view, scene.revision, inputs.listeners, inputs.sources, inputs.filtering),
                                    "publish an independent owner");
            CHECK(StagePerceptionSightAtSensePoll(view, *sameRevision, result, listener, memory).HasError());
            CHECK(memory.StoredCount() == 0);
            REQUIRE(StagePerceptionSightAtSensePoll(view, *scene.spatial, result, listener, memory).HasValue());
            CHECK(memory.StoredCount() == 1);
        }

        TEST_CASE("Current sight staging reaches memory and rejects policy-revoked observations", "[unit][ai][sight][canonical][filter]") {
            SightScene scene;
            SightWorld physics;
            PerceptionSight sight;
            const AgentHandle agent{AiRuntimeIncarnation::Create(9).Value(), {1, 1}};
            auto memory = std::move(AIPerceptionMemory::Create(77, agent)).Value();
            const auto result = physics.Sample(sight, scene);
            const auto listenerType = PerceptionListenerTypeId::Create(1).Value();
            REQUIRE(StagePerceptionSightAtSensePoll(scene.scene->View(), *scene.spatial, result, listenerType, memory).HasValue());
            CHECK(memory.StoredCount() == 1);
            auto miss = result;
            miss.simulationTick = result.simulationTick + 1;
            miss.observations[0].evidence = PerceptionSightEvidence::OutsideCone;
            miss.observations[0].sourcePosition = Math::WorldCoordinate64::FromMillimeters(1000, 0, 0);
            REQUIRE(StagePerceptionSightAtSensePoll(scene.scene->View(), *scene.spatial, miss, listenerType, memory).HasValue());
            const auto remembered = memory.Snapshot(miss.simulationTick, PerceptionSceneLiveness(*scene.scene));
            REQUIRE(remembered.HasValue());
            CHECK(remembered.Value().entries[0].lastKnownPosition == result.observations[0].sourcePosition);
            CHECK(remembered.Value().entries[0].lastSensedTick == result.simulationTick);
            scene.visibility = PerceptionGameplayVisibility::Hidden;
            scene.Publish();
            CHECK(StagePerceptionSightAtSensePoll(scene.scene->View(), *scene.spatial, result, listenerType, memory).HasError());
            auto replay = result;
            replay.spatialRevision = scene.revision;
            CHECK(StagePerceptionSightAtSensePoll(scene.scene->View(), *scene.spatial, replay, listenerType, memory).HasError());
        }

        TEST_CASE("Empty sight results from a revoked policy cannot advance memory", "[unit][ai][sight][canonical][filter]") {
            SightScene scene;
            const auto revoked = scene.spatial;
            const AgentHandle agent{AiRuntimeIncarnation::Create(9).Value(), {1, 1}};
            auto memory = std::move(AIPerceptionMemory::Create(77, agent)).Value();
            const PerceptionSightResult empty{.simulationTick = 10, .spatialRevision = revoked->Revision(), .listener = scene.listener};
            scene.Publish();
            const auto staged =
                StagePerceptionSightAtSensePoll(scene.scene->View(), *revoked, empty, PerceptionListenerTypeId::Create(1).Value(), memory);
            REQUIRE(staged.HasError());
            CHECK(staged.ErrorValue().code.Value() == AIErrors::PerceptionSpatialStale.code.Value());
            CHECK(memory.StoredCount() == 0);
            CHECK(memory.AdvanceTo(1).HasValue());
        }

        TEST_CASE("Sight reset destruction revocation and world teardown close pending work", "[unit][ai][sight][canonical]") {
            SightScene scene;
            SightWorld physics;
            PerceptionSight sight;
            const auto frame = physics.Queue(sight, scene, {}, 1);
            SECTION("reset then re-admit") {
                sight.Reset();
                CHECK_FALSE(PerceptionSightTestAccess::Pending(sight));
                physics.Advance();
                CHECK(physics.Sample(sight, scene).observations[0].visible);
                return;
            }
            SECTION("scene replacement") {
                SightScene replacement{88};
                scene.scene.reset();
                const auto stale = sight.Poll(replacement.scene->View(), scene.revision, Publication(physics.capability, frame));
                REQUIRE(stale.HasValue());
                CHECK_FALSE(stale.Value().observations[0].visible);
                CHECK_FALSE(PerceptionSightTestAccess::Pending(sight));
                return;
            }
            SECTION("destructor cancels") {
                sight.Reset();
                {
                    PerceptionSight temporary;
                    (void)physics.Queue(temporary, scene, {}, 1);
                }
                CHECK(physics.world->ProcessQueryBatch().HasValue());
                return;
            }
            SECTION("revocation") {
                REQUIRE(physics.world->RevokeQueryEventCapability(physics.capability).HasValue());
            }
            SECTION("world teardown") {
                physics.world->Shutdown();
                physics.world.reset();
                physics.runtime.reset();
            }
            const auto failed = sight.Poll(scene.scene->View(), scene.revision, Publication(physics.capability, frame));
            CHECK(failed.HasError());
            CHECK_FALSE(PerceptionSightTestAccess::Pending(sight));
            CHECK(sight.Poll(scene.scene->View(), scene.revision, Publication(physics.capability, frame)).HasError());
        }

        TEST_CASE("Sight malformed copied completions fail terminally without publishing visibility",
                  "[unit][ai][sight][canonical][fault]") {
            SightScene scene;
            SightWorld physics;
            (void)physics.Box(-5);
            physics.Advance();
            PerceptionSight sight;
            const auto frame = physics.CompletePending(sight, scene);
            auto malformed = PerceptionSightTestAccess::Completion(sight);
            REQUIRE(malformed.entries.size() == 1);
            REQUIRE(malformed.entries[0].hits.size() == 1);
            SECTION("wrong entry count") {
                malformed.entries.clear();
            }
            SECTION("wrong hit count") {
                malformed.entries[0].hits.clear();
            }
            SECTION("missing filter schema") {
                malformed.entries[0].completion.result.filterSchemaGeneration = 0;
            }
            SECTION("missing broadphase generation") {
                malformed.entries[0].completion.result.broadphaseSnapshotGeneration = 0;
            }
            SECTION("wrong completion tick") {
                ++malformed.entries[0].completion.completedTick;
            }
            SECTION("wrong publication") {
                ++malformed.entries[0].completion.publicationRevision;
            }
            SECTION("foreign hit") {
                malformed.entries[0].hits[0].body.world = Physics::PhysicsWorldId::Create(52).Value();
            }
            SECTION("wrong hit schema") {
                ++malformed.entries[0].hits[0].filterSchemaGeneration;
            }
            SECTION("invalid hit response") {
                malformed.entries[0].hits[0].response = static_cast<Physics::PhysicsQueryResponse>(255);
            }
            const auto failed = PerceptionSightTestAccess::Consume(sight, malformed);
            CHECK(failed.HasError());
            CHECK_FALSE(PerceptionSightTestAccess::Pending(sight));
            CHECK_FALSE(PerceptionSightTestAccess::Current(sight).observations[0].visible);
            CHECK(sight.Poll(scene.scene->View(), scene.revision, Publication(physics.capability, frame)).HasError());
            physics.Advance();
            CHECK(physics.Sample(sight, scene).observations[0].evidence == PerceptionSightEvidence::Occluded);
        }

        TEST_CASE("Sight truncated empty evidence remains unknown and does not produce Clear", "[unit][ai][sight][canonical][fault]") {
            SightScene scene;
            SightWorld physics;
            PerceptionSight sight;
            REQUIRE(physics.Sample(sight, scene).observations[0].visible);
            physics.Advance();
            (void)physics.CompletePending(sight, scene);
            auto truncated = PerceptionSightTestAccess::Completion(sight);
            truncated.entries[0].completion.result.truncated = true;
            const auto result = PerceptionSightTestAccess::Consume(sight, truncated);
            REQUIRE(result.HasValue());
            CHECK(result.Value().observations[0].evidence == PerceptionSightEvidence::QueryTruncated);
            CHECK(result.Value().observations[0].visible);
            CHECK_FALSE(PerceptionSightTestAccess::Pending(sight));
        }
#endif
    }  // namespace
}  // namespace Horo::AI
