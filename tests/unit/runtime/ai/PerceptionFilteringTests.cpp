#include "AiTestSupport.h"
#include "Horo/AI/AIScenePerceptionSource.h"
#include "Horo/AI/EnvironmentQueryGenerators.h"
#include "Horo/AI/EnvironmentQueryPerception.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Horo::AI {
    namespace {
        using TestSupport::ExpectError;
        using TestSupport::MakeIdentity;

        TEST_CASE("Typed perception policies resolve directional affiliations and disclosure", "[unit][ai][perception][filter]") {
            PerceptionFilteringPolicy policy;
            PerceptionParticipantFilter listener{.team = {1}};
            PerceptionParticipantFilter source{.team = {1}};
            PerceptionListenerFilter filter{.affiliations = 1};
            CHECK(AllowsPerception(policy, listener, source, filter));
            source.team = {2};
            CHECK_FALSE(AllowsPerception(policy, listener, source, filter));
            filter.affiliations = 4;
            CHECK(AllowsPerception(policy, listener, source, filter));
            source.team = {};
            CHECK_FALSE(AllowsPerception(policy, listener, source, filter));
            filter.affiliations = 2;
            CHECK(AllowsPerception(policy, listener, source, filter));
            listener.team = {};
            filter.teams = PerceptionTeamFilter::Same;
            CHECK_FALSE(AllowsPerception(policy, listener, source, filter));
            listener.team = {1};
            source.team = {2};
            filter.teams = PerceptionTeamFilter::Any;
            policy.relationships[0] = {{1}, {2}, {PerceptionAffiliation::Custom, {99}}};
            policy.relationshipCount = 1;
            REQUIRE(ValidatePerceptionFiltering(policy).HasValue());
            CHECK_FALSE(AllowsPerception(policy, listener, source, filter));
            filter.custom[0] = {99};
            filter.customCount = 1;
            CHECK(AllowsPerception(policy, listener, source, filter));
            CHECK_FALSE(AllowsPerception(policy, source, listener, filter));
            source.visibility = PerceptionGameplayVisibility::TeamOnly;
            CHECK_FALSE(AllowsPerception(policy, listener, source, filter));
            source.visibility = PerceptionGameplayVisibility::Hidden;
            CHECK_FALSE(AllowsPerception(policy, listener, source, filter));
            source.visibility = PerceptionGameplayVisibility::Everyone;
            source.mask = 2;
            CHECK_FALSE(AllowsPerception(policy, listener, source, filter));
            source.mask = 1;
            listener.mask = 2;
            CHECK_FALSE(AllowsPerception(policy, listener, source, filter));
            listener.mask = 1;
            filter.custom[0] = {100};
            CHECK_FALSE(AllowsPerception(policy, listener, source, filter));
        }

        TEST_CASE("Malformed bounded perception policy is rejected", "[unit][ai][perception][filter]") {
            PerceptionFilteringPolicy policy;
            SECTION("oversized") {
                policy.relationshipCount = 65;
            }
            SECTION("duplicate directional teams") {
                policy.relationshipCount = 2;
                policy.relationships[0] = {{1}, {2}, {PerceptionAffiliation::Friendly, {}}};
                policy.relationships[1] = policy.relationships[0];
            }
            SECTION("missing custom identity") {
                policy.relationshipCount = 1;
                policy.relationships[0].affiliation.kind = PerceptionAffiliation::Custom;
            }
            SECTION("unexpected custom identity") {
                policy.relationshipCount = 1;
                policy.relationships[0].affiliation.custom = {1};
            }
            SECTION("unknown enum") {
                policy.relationshipCount = 1;
                policy.relationships[0].affiliation.kind = PerceptionAffiliation::Count;
            }
            CHECK(ValidatePerceptionFiltering(policy).HasError());
            PerceptionListenerFilter filter;
            filter.customCount = 9;
            CHECK(ValidatePerceptionParticipant({}, filter).HasError());
            filter.customCount = 2;
            filter.custom[0] = {1};
            filter.custom[1] = {1};
            CHECK(ValidatePerceptionParticipant({}, filter).HasError());
            filter.customCount = 9;
            CHECK_FALSE(AllowsPerception({}, {}, {}, filter));
        }

        struct PublicationFixture final {
            AgentHandle agent{AiRuntimeIncarnation::Create(7).Value(), {1, 1}};
            std::unique_ptr<Runtime::RuntimeScene> scene;
            std::unique_ptr<BlackboardInstance> blackboard;
            std::shared_ptr<const BlackboardSchema> schema;
            AIPerceptionMemory memory{
                std::move(AIPerceptionMemory::Create(77, agent, {.listenerMaximumEntries = 32, .profileMaximumEntries = 32})).Value()};
            PerceptionSpatialBroadphase broadphase;
            PerceptionSpatialListener listener;
            PerceptionSpatialSource source;
            std::vector<PerceptionSpatialSource> additional;
            std::vector<PerceptionSpatialListener> additionalListeners;
            std::optional<PerceptionPublication> preparedPublication;
            PerceptionBlackboardProjection keys{MakeIdentity<BlackboardKeyId>(1), MakeIdentity<BlackboardKeyId>(2)};

            explicit PublicationFixture(const std::size_t sourceCount = 1) {
                InitializeParticipants(sourceCount);
                Publish(1);
                InitializeBlackboard();
                auto prepared = Prepare(keys);
                REQUIRE(prepared.HasValue());
                preparedPublication.emplace(std::move(prepared).Value());
                SeedMemory();
            }

            [[nodiscard]] Result<PerceptionPublication> Prepare(PerceptionBlackboardProjection projection) const {
                return PerceptionPublication::PrepareAtSafePoint(scene->View(), listener.entity, *blackboard, projection);
            }

            [[nodiscard]] PerceptionPublication &Publication() {
                return *preparedPublication;
            }

            void InitializeParticipants(const std::size_t sourceCount) {
                Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{1}, Runtime::SceneDefinitionRevision{1}};
                for (std::size_t index = 1; index <= sourceCount + 1; ++index)
                    builder.Add({.object = Runtime::SceneObjectId{index}});
                builder.Add({.object = Runtime::SceneObjectId{1000}});
                const auto definition = std::move(builder).Build();
                REQUIRE(definition.HasValue());
                auto created = Runtime::RuntimeScene::Create(definition.Value(), Runtime::SceneRuntimeId{77});
                REQUIRE(created.HasValue());
                scene = std::move(created).Value();
                listener.entity = *scene->View().Find(Runtime::SceneObjectId{1});
                listener.senses[0] = SenseTypeIds::Sight;
                listener.senseCount = 1;
                source.entity = *scene->View().Find(Runtime::SceneObjectId{2});
                source.layers = 1;
                source.senses[0] = SenseTypeIds::Sight;
                source.senseCount = 1;
                for (std::size_t index = 2; index <= sourceCount; ++index) {
                    auto next = source;
                    next.entity = *scene->View().Find(Runtime::SceneObjectId{index + 1});
                    additional.push_back(next);
                }
            }

            void InitializeBlackboard() {
                const std::array descriptors{BlackboardKeyDescriptor{.key = keys.sources,
                                                                     .kind = BlackboardValueKind::EntityReference,
                                                                     .cardinality = BlackboardValueCardinality::Collection,
                                                                     .maximumCollectionElements = 16,
                                                                     .defaultValue = BlackboardValue{BlackboardCollectionValue{
                                                                         .elementKind = BlackboardValueKind::EntityReference}}},
                                             BlackboardKeyDescriptor{.key = keys.positions,
                                                                     .kind = BlackboardValueKind::WorldCoordinate,
                                                                     .cardinality = BlackboardValueCardinality::Collection,
                                                                     .maximumCollectionElements = 16,
                                                                     .defaultValue = BlackboardValue{BlackboardCollectionValue{
                                                                         .elementKind = BlackboardValueKind::WorldCoordinate}}},
                                             BlackboardKeyDescriptor{.key = MakeIdentity<BlackboardKeyId>(3),
                                                                     .kind = BlackboardValueKind::Boolean,
                                                                     .maximumCollectionElements = 1,
                                                                     .defaultValue = BlackboardValue{BlackboardScalarValue{false}}}};
                auto capturedSchema =
                    BlackboardSchema::Capture({MakeIdentity<BlackboardSchemaId>(1), 1, BlackboardUnknownValuePolicy::Reject, descriptors});
                REQUIRE(capturedSchema.HasValue());
                auto owned = std::make_shared<const BlackboardSchema>(std::move(capturedSchema).Value());
                auto instance = BlackboardInstance::Create({agent, owned->Identity(), 1, 1, 1}, owned);
                REQUIRE(instance.HasValue());
                schema = owned;
                blackboard = std::move(instance).Value();
            }

            void SeedMemory() {
                REQUIRE(memory
                            .Observe({.key = {MakeIdentity<PerceptionListenerTypeId>(1), SenseTypeIds::Sight, StimulusTypeIds::Visual,
                                              ProjectPerceptionSource(source.entity)},
                                      .position = Math::WorldCoordinate64::FromMillimeters(999, 0, 0)},
                                     1)
                            .HasValue());
                for (const auto &extra : additional)
                    REQUIRE(memory
                                .Observe({.key = {MakeIdentity<PerceptionListenerTypeId>(1), SenseTypeIds::Sight, StimulusTypeIds::Visual,
                                                  ProjectPerceptionSource(extra.entity)},
                                          .position = {}},
                                         1)
                                .HasValue());
            }

            void Publish(std::uint64_t revision) {
                std::vector<PerceptionSpatialSource> declared{source};
                declared.insert(declared.end(), additional.begin(), additional.end());
                std::vector<PerceptionSpatialListener> listeners{listener};
                listeners.insert(listeners.end(), additionalListeners.begin(), additionalListeners.end());
                REQUIRE(broadphase.Publish(scene->View(), revision, listeners, declared).HasValue());
            }

            [[nodiscard]] Result<PerceptionPublicationSnapshot> Sync(std::uint64_t tick = 1) {
                return Publication().PublishAtBlackboardSync(*scene, broadphase, memory, *blackboard, tick);
            }

            [[nodiscard]] BlackboardCollectionValue Read(BlackboardKeyId key) const {
                const auto snapshot = blackboard->Snapshot();
                REQUIRE(snapshot.HasValue());
                const auto value = snapshot.Value().Read(key);
                REQUIRE(value.HasValue());
                REQUIRE(value.Value().has_value());
                return std::get<BlackboardCollectionValue>(*value.Value());
            }
        };

        TEST_CASE("Denied memory cannot reach blackboard or debug and policy replacement publishes once",
                  "[unit][ai][perception][filter]") {
            PublicationFixture fixture;
            const auto first = fixture.Sync();
            REQUIRE(first.HasValue());
            CHECK(first.Value().memory.count == 1);
            ExpectError(fixture.blackboard->CaptureCanonical(), AIErrors::BlackboardInstanceStale);
            CHECK(fixture.Read(fixture.keys.sources).count == 1);
            CHECK(std::get<Math::WorldCoordinate64>(fixture.Read(fixture.keys.positions).elements[0]) ==
                  Math::WorldCoordinate64::FromMillimeters(999, 0, 0));
            SECTION("hidden") {
                fixture.source.visibility = PerceptionGameplayVisibility::Hidden;
            }
            SECTION("listener mask") {
                fixture.listener.filtering.mask = 2;
            }
            SECTION("source mask") {
                fixture.source.listenerMask = 2;
            }
            SECTION("affiliation") {
                fixture.listener.admission.affiliations = 4;
            }
            SECTION("same team required") {
                fixture.listener.admission.teams = PerceptionTeamFilter::Same;
            }
            fixture.Publish(2);
            ExpectError(fixture.Publication().Current(fixture.scene->View(), fixture.broadphase, *fixture.blackboard),
                        AIErrors::PerceptionSpatialStale);
            const auto denied = fixture.Sync();
            REQUIRE(denied.HasValue());
            CHECK(denied.Value().revision == first.Value().revision + 1);
            CHECK(denied.Value().memory.count == 0);
            CHECK_FALSE(denied.Value().memory.entries[0].key.source.IsValid());
            CHECK(fixture.Read(fixture.keys.sources).count == 0);
            CHECK(fixture.Read(fixture.keys.positions).count == 0);
            const auto again = fixture.Sync();
            REQUIRE(again.HasValue());
            CHECK(again.Value().revision == denied.Value().revision);
            CHECK(again.Value().blackboardRevision == denied.Value().blackboardRevision);
            CHECK(
                fixture.broadphase.Current()
                    ->Query(
                        {.listener = fixture.listener.entity, .sense = SenseTypeIds::Sight, .radiusMillimeters = 1000, .visibleLayers = 1})
                    .Value()
                    .count == 0);
        }

        TEST_CASE("Perception publication rejects filtering from a different Scene with the same IDs", "[unit][ai][perception][filter]") {
            PublicationFixture owner;
            PublicationFixture foreign;
            const auto view = owner.scene->View();
            REQUIRE(view.RuntimeId() == foreign.scene->View().RuntimeId());
            REQUIRE_FALSE(view.SameIncarnation(foreign.scene->View()));
            REQUIRE(owner.listener.entity == foreign.listener.entity);
            REQUIRE(owner.source.entity == foreign.source.entity);
            foreign.source.visibility = PerceptionGameplayVisibility::Hidden;
            foreign.Publish(2);

            const auto publishForeign = [&](const std::uint64_t tick) {
                return owner.Publication().PublishAtBlackboardSync(*owner.scene, foreign.broadphase, owner.memory, *owner.blackboard, tick);
            };
            const auto initialRevision = owner.blackboard->RevisionAtSafePoint();
            ExpectError(publishForeign(1), AIErrors::PerceptionSpatialStale);
            CHECK(owner.blackboard->RevisionAtSafePoint() == initialRevision);
            const auto admitted = owner.Sync();
            REQUIRE(admitted.HasValue());
            REQUIRE(admitted.Value().memory.count == 1);

            ExpectError(publishForeign(2), AIErrors::PerceptionSpatialStale);
            CHECK(owner.blackboard->RevisionAtSafePoint() == admitted.Value().blackboardRevision);
            const auto current = owner.Publication().Current(view, owner.broadphase, *owner.blackboard);
            REQUIRE(current.HasValue());
            CHECK(current.Value().revision == admitted.Value().revision);
            CHECK(owner.Read(owner.keys.sources).count == 1);
        }

        TEST_CASE("EQS perceived candidates use only current authorized actors in stable order", "[unit][ai][eqs][generator]") {
            PublicationFixture fixture(3);
            auto view = fixture.scene->View();
            const auto duplicate = ProjectPerceptionSource(fixture.additional.back().entity);
            REQUIRE(
                fixture.memory
                    .Observe({.key = {MakeIdentity<PerceptionListenerTypeId>(2), SenseTypeIds::Sight, StimulusTypeIds::Visual, duplicate}},
                             1)
                    .HasValue());
            fixture.source.visibility = PerceptionGameplayVisibility::Hidden;
            fixture.Publish(2);
            const auto published = fixture.Sync();
            REQUIRE(published.HasValue());
            REQUIRE(published.Value().memory.count == 3);
            const QueryPerceivedEntitySource source{view, fixture.Publication(), fixture.broadphase, *fixture.blackboard};
            std::array<QueryGeneratedItem, 3> items;
            const QueryGeneratorOutput output{{MakeIdentity<QueryStageId>(1), MakeIdentity<QueryGeneratorId>(2),
                                               MakeIdentity<QueryProviderId>(3), published.Value().revision},
                                              items.size(),
                                              items};
            const auto generated = GenerateQueryPerceivedEntities(source, output);
            REQUIRE(generated.HasValue());
            REQUIRE(generated.Value().itemCount == 2);
            CHECK(std::get<Runtime::EntityRef>(items[0]) == fixture.additional[0].entity);
            CHECK(std::get<Runtime::EntityRef>(items[1]) == fixture.additional[1].entity);
            fixture.Publish(3);
            ExpectError(GenerateQueryPerceivedEntities(source, output), AIErrors::PerceptionSpatialStale);
        }

        TEST_CASE("EQS perception tests fence the authorized listener revision and distinguish lost observations",
                  "[unit][ai][eqs][perception]") {
            PublicationFixture fixture;
            const auto target = fixture.source.entity;
            REQUIRE(fixture.memory
                        .MarkLost({MakeIdentity<PerceptionListenerTypeId>(1), SenseTypeIds::Sight, StimulusTypeIds::Visual,
                                   ProjectPerceptionSource(target)},
                                  1)
                        .HasValue());
            const auto published = fixture.Sync(2);
            REQUIRE(published.HasValue());
            const auto view = fixture.scene->View();
            const QueryPerceivedEntitySource source{view, fixture.Publication(), fixture.broadphase, *fixture.blackboard};
            QueryPerceptionTest test{MakeIdentity<QueryStageId>(3), fixture.agent, published.Value().revision,
                                     QueryPerceptionMatch::Remembered, SenseTypeIds::Sight};
            const auto remembered = EvaluateQueryPerception(source, test, target);
            REQUIRE(remembered.HasValue());
            CHECK(remembered.Value().filter == true);
            REQUIRE(remembered.Value().metric.has_value());
            CHECK(*remembered.Value().metric > 0);
            test.match = QueryPerceptionMatch::CurrentlySensed;
            const auto sensed = EvaluateQueryPerception(source, test, target);
            REQUIRE(sensed.HasValue());
            CHECK(sensed.Value().filter == false);
            CHECK(sensed.Value().metric == 0);
            const auto oldRevision = test.revision++;
            ExpectError(EvaluateQueryPerception(source, test, target), AIErrors::EnvironmentQueryContextStale);
            test.revision = oldRevision;
            fixture.source.visibility = PerceptionGameplayVisibility::Hidden;
            fixture.Publish(2);
            ExpectError(EvaluateQueryPerception(source, test, target), AIErrors::PerceptionSpatialStale);
        }

        TEST_CASE("EQS and debug reads withdraw perception when Gameplay retires a live endpoint", "[unit][ai][eqs][perception]") {
            PublicationFixture fixture(2);
            CancellationSource lifetime;
            auto &emitter = fixture.additional.front();
            SECTION("the listener retires") {
                fixture.listener.ownerCancellation = lifetime.Token();
            }
            SECTION("the observed actor retires") {
                fixture.source.ownerCancellation = lifetime.Token();
            }
            SECTION("only the emitter retires") {
                emitter.ownerCancellation = lifetime.Token();
            }
            fixture.Publish(2);
            const auto provenance = ProjectPerceptionSource(emitter.entity);
            REQUIRE(fixture.memory.ForgetSource(provenance).HasValue());
            const auto target = fixture.source.entity;
            REQUIRE(fixture.memory
                        .Observe({.key = {MakeIdentity<PerceptionListenerTypeId>(1), SenseTypeIds::Sight, StimulusTypeIds::Visual,
                                          ProjectPerceptionSource(target)},
                                  .provenance = provenance},
                                 1)
                        .HasValue());
            const auto published = fixture.Sync();
            REQUIRE(published.HasValue());
            REQUIRE(published.Value().memory.count == 1);
            const auto view = fixture.scene->View();
            const QueryPerceivedEntitySource source{view, fixture.Publication(), fixture.broadphase, *fixture.blackboard};
            const QueryPerceptionTest test{MakeIdentity<QueryStageId>(3), fixture.agent, published.Value().revision,
                                           QueryPerceptionMatch::CurrentlySensed, SenseTypeIds::Sight};
            REQUIRE(EvaluateQueryPerception(source, test, target).HasValue());

            lifetime.RequestCancellation();
            ExpectError(EvaluateQueryPerception(source, test, target), AIErrors::PerceptionSpatialStale);
            ExpectError(fixture.Sync(), AIErrors::PerceptionSpatialStale);
            const auto refreshed = fixture.Sync(2);
            REQUIRE(refreshed.HasValue());
            CHECK(refreshed.Value().memory.count == 0);
            CHECK(fixture.Read(fixture.keys.sources).count == 0);
        }

        TEST_CASE("A source retired by a blackboard observer cannot publish current perception", "[unit][ai][perception][filter]") {
            PublicationFixture fixture;
            CancellationSource lifetime;
            fixture.source.ownerCancellation = lifetime.Token();
            fixture.Publish(2);
            const auto retire = [](void *context, const BlackboardNotificationBatch &) noexcept {
                static_cast<CancellationSource *>(context)->RequestCancellation();
            };
            const auto observer = fixture.blackboard->RegisterObserverAtBlackboardSync(
                {fixture.agent, {fixture.agent.incarnation, {1, 1}}, fixture.keys.sources, retire, &lifetime});
            REQUIRE(observer.HasValue());
            ExpectError(fixture.Sync(), AIErrors::PerceptionSpatialStale);
            ExpectError(fixture.Publication().Current(fixture.scene->View(), fixture.broadphase, *fixture.blackboard),
                        AIErrors::PerceptionSpatialStale);
            REQUIRE(fixture.blackboard->RemoveObserverAtBlackboardSync(observer.Value()).Value());
            REQUIRE(fixture.Sync().HasValue());
            CHECK(fixture.Read(fixture.keys.sources).count == 0);
        }

        TEST_CASE("Perception policy authority survives movement and revokes when disclosure changes", "[unit][ai][eqs][perception]") {
            PublicationFixture fixture;
            const auto first = fixture.broadphase.CurrentFor(fixture.scene->View());
            REQUIRE(first);
            const auto distinct = std::make_unique<PublicationFixture>();
            REQUIRE(distinct->scene->View().RuntimeId() == fixture.scene->View().RuntimeId());
            CHECK_FALSE(fixture.broadphase.CurrentFor(distinct->scene->View()));
            const auto positionAuthority = first->ReadAuthorization();
            const auto policyAuthority = first->ReadPolicyAuthorization();
            REQUIRE(policyAuthority->IsCurrent());

            fixture.source.position = Math::WorldCoordinate64::FromMillimeters(42, 0, 0);
            fixture.Publish(2);
            CHECK_FALSE(positionAuthority->IsCurrent());
            CHECK(policyAuthority->IsCurrent());
            CHECK(fixture.broadphase.Current()->ReadPolicyAuthorization() == policyAuthority);

            SECTION("Gameplay visibility changes") {
                fixture.source.visibility = PerceptionGameplayVisibility::Hidden;
            }
            SECTION("the source changes its host-defined affiliation") {
                ++fixture.source.affiliation;
            }
            fixture.Publish(3);
            CHECK_FALSE(policyAuthority->IsCurrent());
            CHECK(fixture.broadphase.Current()->ReadPolicyAuthorization()->IsCurrent());
        }

        TEST_CASE("EQS Perception refuses a distinct Scene that reuses the source identities", "[unit][ai][eqs][perception]") {
            PublicationFixture original;
            const auto published = original.Sync(2);
            REQUIRE(published.HasValue());
            const QueryPerceptionTest test{MakeIdentity<QueryStageId>(3), original.agent, published.Value().revision,
                                           QueryPerceptionMatch::Remembered, SenseTypeIds::Sight};
            const auto target = original.source.entity;
            const auto replacement = std::make_unique<PublicationFixture>();
            REQUIRE(replacement->source.entity == target);
            REQUIRE(replacement->listener.entity == original.listener.entity);
            const auto view = replacement->scene->View();
            const QueryPerceivedEntitySource mixed{view, original.Publication(), original.broadphase, *original.blackboard};
            ExpectError(EvaluateQueryPerception(mixed, test, target), AIErrors::PerceptionSpatialStale);
            ExpectError(original.Publication().PublishAtBlackboardSync(*replacement->scene, original.broadphase, original.memory,
                                                                       *original.blackboard, 3),
                        AIErrors::PerceptionSpatialStale);
        }

        TEST_CASE("one perception projection issues one blackboard notification and rejects recursive publication",
                  "[unit][ai][perception][filter]") {
            PublicationFixture fixture;

            struct Probe final {
                PublicationFixture *fixture;
                std::size_t calls{};
                std::size_t changedKeys{};
                bool rejected{};
            } probe{&fixture};

            const auto notify = [](void *context, const BlackboardNotificationBatch &batch) noexcept {
                auto &state = *static_cast<Probe *>(context);
                ++state.calls;
                state.changedKeys = batch.Changes().size();
                const auto recursive = state.fixture->Sync(1000);
                state.rejected =
                    recursive.HasError() && recursive.ErrorValue().code.Value() == AIErrors::BlackboardReentrantMutation.code.Value();
            };
            const auto observer = fixture.blackboard->RegisterObserverAtBlackboardSync(
                {fixture.agent, {fixture.agent.incarnation, {1, 1}}, fixture.keys.sources, notify, &probe});
            REQUIRE(observer.HasValue());
            REQUIRE(fixture.Sync().HasValue());
            REQUIRE(fixture.Sync().HasValue());
            CHECK(probe.calls == 1);
            CHECK(probe.changedKeys == 2);
            CHECK(probe.rejected);
            REQUIRE(fixture.blackboard->RemoveObserverAtBlackboardSync(observer.Value()).Value());
            const auto next = fixture.Sync(2);
            REQUIRE(next.HasValue());
            CHECK(next.Value().memory.count == 1);
        }

        TEST_CASE("A second blackboard with matching generations cannot reenter a perception publication",
                  "[unit][ai][perception][filter]") {
            PublicationFixture fixture;
            auto other = BlackboardInstance::Create(fixture.blackboard->Binding(), fixture.schema);
            REQUIRE(other.HasValue());
            const auto initialRevision = other.Value()->RevisionAtSafePoint();
            struct Probe final {
                PublicationFixture &fixture;
                BlackboardInstance &other;
                bool rejected{};
            } probe{fixture, *other.Value()};
            const auto notify = [](void *context, const BlackboardNotificationBatch &) noexcept {
                auto &state = *static_cast<Probe *>(context);
                auto &owner = state.fixture;
                const auto nested = owner.Publication().PublishAtBlackboardSync(*owner.scene, owner.broadphase, owner.memory,
                                                                               state.other, 1000);
                state.rejected = nested.HasError() && nested.ErrorValue().code.Value() == AIErrors::PerceptionSpatialStale.code.Value();
            };
            const auto observer = fixture.blackboard->RegisterObserverAtBlackboardSync(
                {fixture.agent, {fixture.agent.incarnation, {1, 1}}, fixture.keys.sources, notify, &probe});
            REQUIRE(observer.HasValue());
            REQUIRE(fixture.Sync().HasValue());
            REQUIRE(fixture.blackboard->RemoveObserverAtBlackboardSync(observer.Value()).Value());
            CHECK(probe.rejected);
            CHECK(other.Value()->RevisionAtSafePoint() == initialRevision);
            const auto next = fixture.Sync(2);
            REQUIRE(next.HasValue());
            CHECK(next.Value().memory.count == 1);
        }

        TEST_CASE("Perception follows the admitted board through ownership transfer but rejects an equal-revision peer",
                  "[unit][ai][perception][filter]") {
            PublicationFixture fixture;
            auto admitted = std::move(fixture.blackboard);
            auto other = BlackboardInstance::Create(admitted->Binding(), fixture.schema);
            REQUIRE(other.HasValue());
            const auto view = fixture.scene->View();
            auto prepared = PerceptionPublication::PrepareAtSafePoint(view, fixture.listener.entity, *other.Value(), fixture.keys);
            REQUIRE(prepared.HasValue());
            auto peer = std::move(prepared).Value();
            const auto publish = [&](PerceptionPublication &publisher, BlackboardInstance &board) {
                return publisher.PublishAtBlackboardSync(*fixture.scene, fixture.broadphase, fixture.memory, board, 1);
            };
            REQUIRE(publish(fixture.Publication(), *admitted).HasValue());
            REQUIRE(publish(peer, *other.Value()).HasValue());
            REQUIRE(admitted->RevisionAtSafePoint() == other.Value()->RevisionAtSafePoint());
            REQUIRE(fixture.Publication().Current(view, fixture.broadphase, *admitted).HasValue());
            ExpectError(fixture.Publication().Current(view, fixture.broadphase, *other.Value()), AIErrors::PerceptionSpatialStale);
            admitted.reset();
            ExpectError(publish(fixture.Publication(), *other.Value()), AIErrors::PerceptionSpatialStale);
            CHECK(peer.Current(view, fixture.broadphase, *other.Value()).HasValue());
        }

        TEST_CASE("Perception withholds a publication revoked by a blackboard observer", "[unit][ai][perception][filter]") {
            PublicationFixture fixture;

            struct Probe final {
                PublicationFixture &fixture;
                bool replaced{};
            } probe{fixture};

            const auto replace = [](void *context, const BlackboardNotificationBatch &) noexcept {
                auto &state = *static_cast<Probe *>(context);
                auto &fixture = state.fixture;
                fixture.source.visibility = PerceptionGameplayVisibility::Hidden;
                state.replaced =
                    fixture.broadphase.Publish(fixture.scene->View(), 2, std::span{&fixture.listener, 1}, std::span{&fixture.source, 1})
                        .HasValue();
            };
            const auto observer = fixture.blackboard->RegisterObserverAtBlackboardSync(
                {fixture.agent, {fixture.agent.incarnation, {1, 1}}, fixture.keys.sources, replace, &probe});
            REQUIRE(observer.HasValue());
            const auto refused = fixture.Sync();
            CHECK(probe.replaced);
            ExpectError(refused, AIErrors::PerceptionSpatialStale);
            ExpectError(fixture.Publication().Current(fixture.scene->View(), fixture.broadphase, *fixture.blackboard),
                        AIErrors::PerceptionSpatialStale);
            ExpectError(fixture.blackboard->Snapshot().Value().Read(fixture.keys.sources), AIErrors::BlackboardInstanceStale);

            REQUIRE(fixture.blackboard->RemoveObserverAtBlackboardSync(observer.Value()).Value());
            const auto recovered = fixture.Sync();
            REQUIRE(recovered.HasValue());
            CHECK(recovered.Value().memory.count == 0);
            CHECK(fixture.Read(fixture.keys.sources).count == 0);
        }

        TEST_CASE("Staged perception refreshes and forgetting publish once per listener tick", "[unit][ai][perception][filter]") {
            PublicationFixture fixture;
            const auto first = fixture.Sync();
            REQUIRE(first.HasValue());
            REQUIRE(first.Value().memory.count == 1);
            const auto key = first.Value().memory.entries[0].key;
            const auto lastPosition = Math::WorldCoordinate64::FromMillimeters(3000, 0, 0);
            REQUIRE(fixture.memory.Observe({.key = key, .position = {}}, 2).HasValue());
            REQUIRE(fixture.memory.Observe({.key = key, .position = lastPosition}, 2).HasValue());
            CHECK(fixture.blackboard->RevisionAtSafePoint() == first.Value().blackboardRevision);
            const auto refreshed = fixture.Sync(2);
            REQUIRE(refreshed.HasValue());
            CHECK(refreshed.Value().revision == first.Value().revision + 1);
            CHECK(refreshed.Value().blackboardRevision == first.Value().blackboardRevision + 1);
            REQUIRE(refreshed.Value().memory.count == 1);
            REQUIRE(fixture.Read(fixture.keys.positions).count == 1);
            CHECK(std::get<Math::WorldCoordinate64>(fixture.Read(fixture.keys.positions).elements[0]) == lastPosition);
            const auto repeated = fixture.Sync(2);
            REQUIRE(repeated.HasValue());
            CHECK(repeated.Value().revision == refreshed.Value().revision);

            REQUIRE(fixture.memory.ForgetSource(key.source).HasValue());
            const auto forgotten = fixture.Sync(3);
            REQUIRE(forgotten.HasValue());
            CHECK(forgotten.Value().revision == refreshed.Value().revision + 1);
            CHECK(forgotten.Value().blackboardRevision == refreshed.Value().blackboardRevision + 1);
            CHECK(forgotten.Value().memory.count == 0);
            CHECK(fixture.Read(fixture.keys.positions).count == 0);
            CHECK(fixture.Read(fixture.keys.sources).count == 0);
        }

        TEST_CASE("17 through 32 admitted records fail without partial blackboard or debug publication", "[unit][ai][perception][filter]") {
            for (std::size_t count = 17; count <= 32; ++count) {
                INFO("memory entries: " << count);
                PublicationFixture fixture(count);
                ExpectError(fixture.Sync(), AIErrors::PerceptionDescriptorLimitExceeded);
                CHECK(fixture.Publication().RejectedByCapacity() == count);
                CHECK(fixture.Read(fixture.keys.sources).count == 0);
                CHECK(fixture.Read(fixture.keys.positions).count == 0);
                CHECK(fixture.blackboard->CaptureCanonical().HasValue());
                CHECK(fixture.Publication().Current(fixture.scene->View(), fixture.broadphase, *fixture.blackboard).HasError());
                for (auto &extra : fixture.additional)
                    extra.visibility = PerceptionGameplayVisibility::Hidden;
                fixture.Publish(2);
                const auto first = fixture.Sync();
                REQUIRE(first.HasValue());
                REQUIRE(first.Value().memory.count == 1);
                CHECK(fixture.Publication().RejectedByCapacity() == 0);
                for (auto &extra : fixture.additional)
                    extra.visibility = PerceptionGameplayVisibility::Everyone;
                fixture.Publish(3);
                ExpectError(fixture.Sync(), AIErrors::PerceptionDescriptorLimitExceeded);
                ExpectError(fixture.blackboard->Snapshot().Value().Read(fixture.keys.sources), AIErrors::BlackboardInstanceStale);
                ExpectError(fixture.blackboard->Snapshot().Value().Read(fixture.keys.positions), AIErrors::BlackboardInstanceStale);
                CHECK(fixture.blackboard->Snapshot().Value().Revision().Value() == first.Value().blackboardRevision);
                CHECK(fixture.Publication().Current(fixture.scene->View(), fixture.broadphase, *fixture.blackboard).HasError());
                for (auto &extra : fixture.additional)
                    extra.visibility = PerceptionGameplayVisibility::Hidden;
                fixture.Publish(4);
                const auto recovered = fixture.Sync();
                REQUIRE(recovered.HasValue());
                CHECK(recovered.Value().revision == first.Value().revision + 1);
            }
        }

        TEST_CASE("Accepted policy denial revokes ordinary reads even when 17 replacement facts overflow",
                  "[unit][ai][perception][filter]") {
            PublicationFixture fixture(18);
            for (auto &extra : fixture.additional)
                extra.visibility = PerceptionGameplayVisibility::Hidden;
            fixture.Publish(2);
            const auto allowed = fixture.Sync();
            REQUIRE(allowed.HasValue());
            const auto retained = fixture.blackboard->Snapshot().Value();
            REQUIRE(std::get<BlackboardCollectionValue>(*retained.Read(fixture.keys.sources).Value()).count == 1);
            fixture.source.visibility = PerceptionGameplayVisibility::Hidden;
            for (auto &extra : fixture.additional)
                extra.visibility = PerceptionGameplayVisibility::Everyone;
            fixture.Publish(3);
            ExpectError(fixture.Sync(), AIErrors::PerceptionDescriptorLimitExceeded);
            ExpectError(retained.Read(fixture.keys.sources), AIErrors::BlackboardInstanceStale);
            ExpectError(retained.Read(fixture.keys.positions), AIErrors::BlackboardInstanceStale);
            const auto current = fixture.blackboard->Snapshot().Value();
            ExpectError(current.Read(fixture.keys.sources), AIErrors::BlackboardInstanceStale);
            ExpectError(current.Read(fixture.keys.positions), AIErrors::BlackboardInstanceStale);
            REQUIRE(current.Read(MakeIdentity<BlackboardKeyId>(3)).HasValue());
            CHECK_FALSE(std::get<bool>(std::get<BlackboardScalarValue>(*current.Read(MakeIdentity<BlackboardKeyId>(3)).Value())));
            ExpectError(fixture.blackboard->CaptureCanonical(), AIErrors::BlackboardInstanceStale);
            CHECK(fixture.Publication().Current(fixture.scene->View(), fixture.broadphase, *fixture.blackboard).HasError());
            for (auto &extra : fixture.additional)
                extra.visibility = PerceptionGameplayVisibility::Hidden;
            fixture.Publish(4);
            const auto recovered = fixture.Sync();
            REQUIRE(recovered.HasValue());
            CHECK(recovered.Value().revision == allowed.Value().revision + 1);
            CHECK(recovered.Value().blackboardRevision == allowed.Value().blackboardRevision + 1);
            CHECK(fixture.Read(fixture.keys.sources).count == 0);
        }

        TEST_CASE("Revoked policy data cannot escape a failed type projection or schema migration", "[unit][ai][perception][filter]") {
            PublicationFixture fixture;
            REQUIRE(fixture.Sync().HasValue());
            const auto retained = fixture.blackboard->Snapshot().Value();
            fixture.source.visibility = PerceptionGameplayVisibility::Hidden;
            fixture.Publish(2);
            const PerceptionBlackboardProjection wrong{fixture.keys.sources, MakeIdentity<BlackboardKeyId>(3)};
            CHECK(fixture.keys.Validate(*fixture.schema).Value() == MaximumBlackboardCollectionElements);
            ExpectError(fixture.Prepare(wrong), AIErrors::BlackboardValueTypeMismatch);
            ExpectError(retained.Read(fixture.keys.sources), AIErrors::BlackboardInstanceStale);
            auto replacement = fixture.blackboard->Binding();
            ++replacement.instanceGeneration;
            ++replacement.schemaGeneration;
            REQUIRE(fixture.blackboard->ReplaceAtBlackboardSync(replacement, fixture.schema).HasValue());
            ExpectError(fixture.Sync(2), AIErrors::PerceptionSpatialStale);
            ExpectError(fixture.blackboard->Snapshot().Value().Read(fixture.keys.sources), AIErrors::BlackboardInstanceStale);
            ExpectError(fixture.blackboard->CaptureCanonical(), AIErrors::BlackboardInstanceStale);
            REQUIRE(fixture.blackboard->ResetAtBlackboardSync().HasValue());
            CHECK(fixture.blackboard->Snapshot().Value().Read(fixture.keys.sources).HasValue());
            CHECK(fixture.blackboard->CaptureCanonical().HasValue());
        }

        TEST_CASE("Selective derived defaults preserve canonical facts without restoring revoked permission",
                  "[unit][ai][perception][filter][canonical]") {
            PublicationFixture fixture;
            REQUIRE(fixture.Sync().HasValue());
            const auto unrelated = MakeIdentity<BlackboardKeyId>(3);
            auto createdUpdate = fixture.blackboard->BeginWriteBatch();
            REQUIRE(createdUpdate.HasValue());
            auto update = std::move(createdUpdate).Value();
            REQUIRE(update.Stage({unrelated, BlackboardValue{BlackboardScalarValue{true}}}).HasValue());
            REQUIRE(fixture.blackboard->CommitAtBlackboardSync(std::move(update)).HasValue());
            const auto retained = fixture.blackboard->Snapshot().Value();
            fixture.source.visibility = PerceptionGameplayVisibility::Hidden;
            fixture.Publish(2);
            const auto rejected = fixture.blackboard->CaptureCanonical();
            ExpectError(rejected, AIErrors::BlackboardInstanceStale);
            CHECK(rejected.ErrorValue().message.find("Reset only the derived keys") != std::string::npos);
            auto createdReset = fixture.blackboard->BeginWriteBatch();
            REQUIRE(createdReset.HasValue());
            auto reset = std::move(createdReset).Value();
            REQUIRE(reset
                        .Stage({fixture.keys.sources,
                                BlackboardValue{BlackboardCollectionValue{.elementKind = BlackboardValueKind::EntityReference}}})
                        .HasValue());
            REQUIRE(reset
                        .Stage({fixture.keys.positions,
                                BlackboardValue{BlackboardCollectionValue{.elementKind = BlackboardValueKind::WorldCoordinate}}})
                        .HasValue());
            REQUIRE(fixture.blackboard->CommitAtBlackboardSync(std::move(reset)).HasValue());
            CHECK(fixture.Read(fixture.keys.sources).count == 0);
            CHECK(fixture.Read(fixture.keys.positions).count == 0);
            ExpectError(retained.Read(fixture.keys.sources), AIErrors::BlackboardInstanceStale);
            const auto captured = fixture.blackboard->CaptureCanonical();
            REQUIRE(captured.HasValue());
            auto binding = fixture.blackboard->Binding();
            ++binding.instanceGeneration;
            const auto restored = BlackboardInstance::CreateFromCanonical(binding, fixture.schema, captured.Value());
            REQUIRE(restored.HasValue());
            const auto snapshot = restored.Value()->Snapshot().Value();
            CHECK(std::get<BlackboardCollectionValue>(*snapshot.Read(fixture.keys.sources).Value()).count == 0);
            CHECK(std::get<BlackboardCollectionValue>(*snapshot.Read(fixture.keys.positions).Value()).count == 0);
            CHECK(std::get<bool>(std::get<BlackboardScalarValue>(*snapshot.Read(unrelated).Value())));
            CHECK(restored.Value()->CaptureCanonical().HasValue());
        }

        TEST_CASE("One policy revokes all recipient leases and preserves unrelated blackboard values", "[unit][ai][perception][filter]") {
            PublicationFixture fixture;
            auto secondListener = fixture.listener;
            secondListener.entity = *fixture.scene->View().Find(Runtime::SceneObjectId{1000});
            fixture.additionalListeners.push_back(secondListener);
            fixture.Publish(2);
            REQUIRE(fixture.Sync().HasValue());
            const AgentHandle secondAgent{AiRuntimeIncarnation::Create(7).Value(), {2, 1}};
            auto secondBoard =
                std::move(BlackboardInstance::Create({secondAgent, fixture.schema->Identity(), 1, 1, 1}, fixture.schema)).Value();
            auto prepared =
                PerceptionPublication::PrepareAtSafePoint(fixture.scene->View(), secondListener.entity, *secondBoard, fixture.keys);
            REQUIRE(prepared.HasValue());
            auto secondPublisher = std::move(prepared).Value();
            auto secondMemory = std::move(AIPerceptionMemory::Create(77, secondAgent)).Value();
            REQUIRE(secondMemory
                        .Observe({.key = {MakeIdentity<PerceptionListenerTypeId>(1), SenseTypeIds::Sight, StimulusTypeIds::Visual,
                                          ProjectPerceptionSource(fixture.source.entity)}},
                                 1)
                        .HasValue());
            REQUIRE(secondPublisher.PublishAtBlackboardSync(*fixture.scene, fixture.broadphase, secondMemory, *secondBoard, 1).HasValue());
            const auto first = fixture.blackboard->Snapshot().Value();
            const auto second = secondBoard->Snapshot().Value();
            fixture.source.visibility = PerceptionGameplayVisibility::Hidden;
            fixture.Publish(3);
            ExpectError(first.Read(fixture.keys.sources), AIErrors::BlackboardInstanceStale);
            ExpectError(second.Read(fixture.keys.sources), AIErrors::BlackboardInstanceStale);
            REQUIRE(first.Read(MakeIdentity<BlackboardKeyId>(3)).HasValue());
            REQUIRE(second.Read(MakeIdentity<BlackboardKeyId>(3)).HasValue());
        }

        TEST_CASE("Policy owner shutdown expires derived read leases held by snapshots", "[unit][ai][perception][filter]") {
            const auto retained = [] {
                PublicationFixture fixture;
                REQUIRE(fixture.Sync().HasValue());
                return fixture.blackboard->Snapshot().Value();
            }();
            ExpectError(retained.Read(MakeIdentity<BlackboardKeyId>(1)), AIErrors::BlackboardInstanceStale);
        }

        TEST_CASE("Invalid policy or projection cannot partially publish", "[unit][ai][perception][filter]") {
            PublicationFixture fixture;
            const auto first = fixture.Sync();
            REQUIRE(first.HasValue());
            const auto retained = fixture.blackboard->Snapshot().Value();
            fixture.listener.admission.customCount = 9;
            CHECK(fixture.broadphase.Publish(fixture.scene->View(), 2, std::span{&fixture.listener, 1}, std::span{&fixture.source, 1})
                      .HasError());
            CHECK(fixture.broadphase.Current()->Revision() == 1);
            REQUIRE(retained.Read(fixture.keys.sources).HasValue());
            CHECK(std::get<BlackboardCollectionValue>(*retained.Read(fixture.keys.sources).Value()).count == 1);
            CHECK(fixture.Publication().Current(fixture.scene->View(), fixture.broadphase, *fixture.blackboard).Value().revision ==
                  first.Value().revision);
            ExpectError(fixture.Prepare({fixture.keys.sources, MakeIdentity<BlackboardKeyId>(999)}),
                        AIErrors::BlackboardUnknownValueRejected);
            CHECK(fixture.Read(fixture.keys.sources).count == 1);
            REQUIRE(fixture.blackboard->TeardownAtBlackboardSync().HasValue());
            CHECK(fixture.Publication().Current(fixture.scene->View(), fixture.broadphase, *fixture.blackboard).HasError());
            fixture.Publication().Reset();
            CHECK(fixture.Publication().Current(fixture.scene->View(), fixture.broadphase, *fixture.blackboard).HasError());
        }
    }  // namespace
}  // namespace Horo::AI
