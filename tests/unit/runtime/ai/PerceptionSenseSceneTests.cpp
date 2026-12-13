#include "AiSceneTestSupport.h"
#include "Horo/AI/AISceneActivation.h"
#include "Horo/AI/AIScenePerceptionSource.h"
#include "Horo/AI/EnvironmentQueryPerception.h"
#include "Horo/AI/PerceptionSenseScene.h"
#include "Horo/Gameplay/LuaPerceptionSense.h"
#include "PerceptionSenseTestSupport.h"

#include <functional>
#include <stdexcept>
#include <thread>

namespace Horo::AI {
    namespace {
        using TestSupport::ExpectError;
        using TestSupport::MakeIdentity;

        struct State final {
            std::atomic_bool admission{true};
            std::function<void()> callback;
            std::function<void()> factoryCallback;
            std::size_t calls{};
            std::size_t destroyed{};
            bool sensed{true};
        };

        /** @brief Test provider receives only facts and records callback entry for pre-admission checks. */
        class Sense final : public IPerceptionSenseProvider {
        public:
            explicit Sense(State &state) : state_(state) {}

            Result<std::size_t> Evaluate(const PerceptionSenseInput &input, std::span<PerceptionSenseSample> output,
                                         AiWorkBudget &budget) override {
                ++state_.calls;
                if (state_.callback)
                    state_.callback();
                for (std::size_t index = 0; index < input.candidates.size(); ++index) {
                    if (!budget.Consume())
                        return Result<std::size_t>::Failure(MakeError(AIErrors::SchedulerBudgetExhausted));
                    output[index] = {static_cast<std::uint32_t>(index), state_.sensed};
                }
                return Result<std::size_t>::Success(input.candidates.size());
            }

        private:
            State &state_;
        };

        struct Fixture final : PerceptionSenseTestSupport::InputFixture {
            std::shared_ptr<State> state{std::make_shared<State>()};
            std::unique_ptr<Runtime::RuntimeScene> scene;
            Runtime::EntityRef listener;
            std::array<PerceptionSpatialSource, 2> sources;
            PerceptionSpatialListener spatialListener;
            PerceptionSpatialBroadphase spatial;
            std::shared_ptr<const PerceptionSenseGeneration> generation;
            std::unique_ptr<PerceptionSenseInstance> instance;
            std::optional<AIPerceptionMemory> memory;
            PerceptionSpatialQuery query;

            Fixture() {
                Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{1}, Runtime::SceneDefinitionRevision{1}};
                for (std::uint64_t index = 1; index <= 3; ++index) {
                    Runtime::RuntimeEntityDefinition entity;
                    entity.object = Runtime::SceneObjectId{index};
                    builder.Add(entity);
                }
                const auto definition = std::move(builder).Build();
                REQUIRE(definition.HasValue());
                auto created = Runtime::RuntimeScene::Create(definition.Value(), Runtime::SceneRuntimeId{77});
                REQUIRE(created.HasValue());
                scene = std::move(created).Value();
                const auto view = scene->View();
                listener = *view.Find(Runtime::SceneObjectId{1});
                binding.listener = ProjectPerceptionSource(listener);
                const auto sense = MakeIdentity<SenseTypeId>(20);
                const PerceptionDescriptorOrigin origin{PerceptionDescriptorSourceKind::Native, MakeIdentity<PerceptionProviderId>(22), 1};
                PerceptionSenseRegistration registration{{{sense, origin, "scene sense", capabilities},
                                                          {MakeIdentity<StimulusTypeId>(21), origin, "scene sample", 1, {}},
                                                          sizeof(Sense),
                                                          4,
                                                          2},
                                                         {state.get(), [](void *raw) -> IPerceptionSenseProvider * {
                    auto &test = *static_cast<State *>(raw);
                    if (test.factoryCallback)
                        test.factoryCallback();
                    return new Sense{test};
                }, [](void *raw, IPerceptionSenseProvider *provider) noexcept {
                    ++static_cast<State *>(raw)->destroyed;
                    delete provider;
                }}};
                auto captured = PerceptionSenseGeneration::Capture(std::span{&registration, 1},
                                                                   std::shared_ptr<const std::atomic_bool>{state, &state->admission});
                REQUIRE(captured.HasValue());
                generation = captured.Value();
                instance = Instance(generation);
                auto admitted = AIPerceptionMemory::Create(77, binding.agent);
                REQUIRE(admitted.HasValue());
                memory.emplace(std::move(admitted).Value());
                spatialListener.entity = listener;
                spatialListener.senses[0] = sense;
                spatialListener.senseCount = 1;
                for (std::size_t index = 0; index < sources.size(); ++index) {
                    auto &source = sources[index];
                    source.entity = *view.Find(Runtime::SceneObjectId{index + 2});
                    source.position = candidates[index].position;
                    source.layers = 1;
                    source.senses[0] = sense;
                    source.senseCount = 1;
                }
                Publish(1);
                query = {.listener = listener, .sense = sense, .radiusMillimeters = 10'000, .visibleLayers = 1, .maximumCandidates = 2};
            }

            void Publish(std::uint64_t revision) {
                REQUIRE(spatial.Publish(scene->View(), revision, std::span{&spatialListener, 1}, sources).HasValue());
            }

            Result<PerceptionSenseSceneResult> Run(std::uint64_t tick, AiWorkBudget &budget) {
                return RunPerceptionSenseAtSensePoll(scene->View(), spatial, *instance, query, tick, *memory, budget, budget);
            }
        };

        TEST_CASE("Detached perception query admission requires live subject and emitter identities", "[unit][ai][sense-scene][eqs]") {
            Fixture fixture;
            AiWorkBudget senseBudget{100};
            REQUIRE(fixture.Run(1, senseBudget).HasValue());
            const auto view = fixture.scene->View();
            const auto spatial = fixture.spatial.CurrentFor(view);
            REQUIRE(spatial);
            const auto snapshot = fixture.memory->Snapshot(1, PerceptionSceneLiveness(*fixture.scene));
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().count == 2);
            PerceptionQueryInput input{view,
                                       fixture.binding.agent,
                                       spatial->Revision(),
                                       snapshot.Value(),
                                       spatial->ReadPolicyAuthorization(),
                                       fixture.generation};
            const auto registry = CaptureBuiltinQuerySchema();
            REQUIRE(registry.HasValue());
            const auto asset = CreateBuiltinPerceptionQuery(MakeIdentity<QueryId>(1), MakeIdentity<QueryStageId>(1),
                                                            MakeIdentity<QueryStageId>(2), MakeIdentity<QueryResultSchemaId>(1),
                                                            "Current perception", QueryPerceptionMatch::CurrentlySensed, 2);
            REQUIRE(asset.HasValue());
            const auto plan = EnvironmentQueryPlan::Compile(asset.Value(), registry.Value());
            REQUIRE(plan.HasValue());
            const auto providers = QueryContextProviderRegistry::Capture({}, registry.Value());
            REQUIRE(providers.HasValue());
            QueryContextCapture capture;
            const auto contexts = capture.Capture(plan.Value(), registry.Value(), providers.Value(), view,
                                                  {.querier = fixture.listener, .executionRevision = 1});
            REQUIRE(contexts.HasValue());
            const QueryExecutionSettings settings{.submittedTick = 1, .deadlineTick = 5, .maximumCandidates = 2, .bestCount = 1};
            const auto admit = [&] {
                return AdmitBuiltinPerceptionQuery(plan.Value(), registry.Value(), {fixture.binding.agent, contexts.Value()}, input,
                                                   settings);
            };
            REQUIRE(admit().HasValue());

            auto &record = input.memory.entries.front();
            SECTION("foreign subject with the same entity slot") {
                ++record.key.source.sceneIncarnation;
            }
            SECTION("retired subject generation") {
                ++record.key.source.generation;
            }
            SECTION("live subject with retired emitter") {
                record.provenance = ProjectPerceptionSource(fixture.sources.back().entity);
                ++record.provenance.generation;
            }
            ExpectError(admit(), AIErrors::EnvironmentQueryContextStale);
        }

        TEST_CASE("Custom spatial senses stage captured facts and retain omitted memory under truncation", "[unit][ai][sense-scene]") {
            Fixture fixture;
            AiWorkBudget budget{100};
            const auto first = fixture.Run(1, budget);
            REQUIRE(first.HasValue());
            CHECK(first.Value().samples == 2);
            CHECK(budget.Remaining() == 93);
            auto snapshot = fixture.memory->Snapshot(1, PerceptionSceneLiveness(*fixture.scene));
            REQUIRE(snapshot.HasValue());
            CHECK(snapshot.Value().count == 2);
            CHECK(snapshot.Value().entries[0].lastKnownPosition == fixture.sources[0].position);
            fixture.state->sensed = false;
            fixture.query.maximumCandidates = 1;
            const auto second = fixture.Run(2, budget);
            REQUIRE(second.HasValue());
            CHECK(second.Value().truncated);
            snapshot = fixture.memory->Snapshot(2, PerceptionSceneLiveness(*fixture.scene));
            REQUIRE(snapshot.HasValue());
            CHECK_FALSE(snapshot.Value().entries[0].isCurrentlySensed);
            CHECK(snapshot.Value().entries[1].isCurrentlySensed);
        }

        TEST_CASE("Custom spatial senses reserve complete work before invoking providers", "[unit][ai][sense-scene]") {
            Fixture fixture;
            AiWorkBudget budget{6};
            ExpectError(fixture.Run(1, budget), AIErrors::SchedulerBudgetExhausted);
            CHECK(budget.Remaining() == 6);
            CHECK(fixture.state->calls == 0);
            CHECK(fixture.memory->StoredCount() == 0);
        }

        TEST_CASE("Scene provider activation publishes only while its admission is current", "[unit][ai][sense-scene]") {
            Fixture fixture;
            enum class Admission {
                Immediate,
                Nested,
                Rejected,
                Shutdown,
                PollShutdown,
                PollNested,
                BlackboardWrite,
                ForeignRefresh,
                ForeignActivation,
                Despawn,
                ForeignPoll
            };
            auto admission = Admission::Immediate;
            SECTION("initial Scene preparation publishes admitted capabilities") {}
            SECTION("a deferred factory cannot enter nested Perception activation") {
                admission = Admission::Nested;
            }
            SECTION("a rejected deferred factory leaves activation retryable") {
                admission = Admission::Rejected;
            }
            SECTION("a deferred factory retiring the runtime cannot publish a provider") {
                admission = Admission::Shutdown;
            }
            SECTION("retirement keeps the polling provider alive until its callback returns") {
                admission = Admission::PollShutdown;
            }
            SECTION("nested sensing cannot advance the Scene tick while polling a provider") {
                admission = Admission::PollNested;
            }
            SECTION("native sense factories and evaluation cannot publish a previously staged blackboard write") {
                admission = Admission::BlackboardWrite;
            }
            SECTION("a same-ID Scene cannot replace the linked spatial publication") {
                admission = Admission::ForeignRefresh;
            }
            SECTION("a same-ID Scene cannot start the linked native provider") {
                admission = Admission::ForeignActivation;
            }
            SECTION("despawn requires the original spatial owner to retire both endpoints") {
                admission = Admission::Despawn;
            }
            SECTION("a same-ID Scene cannot consume the linked native provider's sensing tick") {
                admission = Admission::ForeignPoll;
            }
            auto controller = TestSupport::MakeFixture(1, 11, 1, 0);
            controller.agent.controller->requiredCapabilities =
                controller.agent.controller->requiredCapabilities.Union(AiCapabilitySet::Of(AiCapability::Perception));
            const auto &contract = fixture.generation->Contracts().front();
            controller.descriptor.perceptionEndpoints = std::make_shared<const AiControllerPerceptionEndpoints>(
                AiControllerPerceptionEndpoints{std::make_shared<const PerceptionDescriptorRegistry>(fixture.Registry(contract)),
                                                {fixture.binding.listenerType},
                                                {contract.sense.identity}});
            Runtime::SceneDefinitionBuilder builder{{1}, {1}};
            builder.Add({.object = {1}, .components = {.aiAgent = controller.agent.agent, .aiController = controller.agent.controller}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            const auto scene = Runtime::RuntimeScene::Create(definition.Value(), {78});
            REQUIRE(scene.HasValue());
            const auto view = scene.Value()->View();
            const auto entity = view.Find({1});
            REQUIRE(entity);
            PerceptionSpatialBroadphase spatial;
            auto created = AiSceneRuntime::Create();
            REQUIRE(created.HasValue());
            auto runtime = std::move(created).Value();
            const auto descriptors = std::array{controller.descriptor};
            const AiScenePerceptionExecution execution{.generation = fixture.generation,
                                                       .capabilities = fixture.capabilities,
                                                       .radiusMillimeters = 10'000,
                                                       .visibleLayers = 1,
                                                       .workUnitsPerTick = 100};
            const bool initialExecution = admission == Admission::Immediate || admission == Admission::PollShutdown ||
                                          admission == Admission::PollNested || admission == Admission::ForeignPoll;
            const AiScenePerceptionActivationInput perception{spatial, {}, [entity](const Runtime::RuntimeSceneView &) {
                return Result<std::vector<AiScenePerceptionPosition>>::Success({{*entity, {}}});
            }, initialExecution ? std::optional{execution} : std::nullopt};
            AiSceneActivationParticipant participant{runtime, descriptors, perception};
            const auto prepared = participant.Prepare(definition.Value(), view);
            REQUIRE(prepared.HasValue());
            REQUIRE(prepared.Value()->ValidatePublication().HasValue());
            prepared.Value()->Publish();
            const auto agent = runtime.CapabilityAtSafePoint().ResolveAgent(controller.agent.agent.agent);
            REQUIRE(agent.HasValue());
            const auto activate = [&] {
                return runtime.ActivatePerceptionAtSafePoint(view, spatial, execution);
            };
            if (admission == Admission::Despawn) {
                const auto previous = spatial.Current();
                REQUIRE(previous->Inputs().listeners.size() == 1);
                REQUIRE(previous->Inputs().sources.size() == 1);
                const auto removed = std::array{*entity};
                PerceptionSpatialBroadphase other;
                auto implicit = runtime.MakeStructuralParticipant(descriptors);
                auto foreign = runtime.MakeStructuralParticipant(descriptors, AiScenePerceptionGroupInput{other});
                // Spatial endpoints already exist before the host starts polling native senses.
                const AiAgentComponent added{.agent = MakeIdentity<AgentId>(2)};
                const Runtime::RuntimeComponentSet components{.aiAgent = added, .aiController = controller.agent.controller};
                const Runtime::RuntimeEntityView addition{.entity = {view.RuntimeId(), {1, 1}}, .components = &components};
                ExpectError(implicit->Prepare(view, std::array{addition}, {}), AIErrors::PerceptionDependencyMissing);
                REQUIRE(activate().HasValue());
                ExpectError(foreign->Prepare(view, {}, removed), AIErrors::PerceptionDependencyMissing);
                CHECK(spatial.Current() == previous);
                CHECK(previous->ReadAuthorization()->IsCurrent());
                REQUIRE(runtime.Find(agent.Value()).HasValue());

                auto candidate = implicit->Prepare(view, {}, removed);
                REQUIRE(candidate.HasValue());
                REQUIRE(candidate.Value()->ValidatePublication().HasValue());
                candidate.Value()->Publish();
                REQUIRE(candidate.Value()->AfterPublication().HasValue());
                CHECK_FALSE(previous->ReadAuthorization()->IsCurrent());
                CHECK(spatial.Current()->Inputs().listeners.empty());
                CHECK(spatial.Current()->Inputs().sources.empty());
                CHECK(fixture.state->destroyed == 1);
                ExpectError(runtime.Find(agent.Value()), AIErrors::HandleInvalid);
                return;
            }
            if (admission == Admission::ForeignRefresh || admission == Admission::ForeignActivation ||
                admission == Admission::ForeignPoll) {
                const auto replacement = Runtime::RuntimeScene::Create(definition.Value(), view.RuntimeId());
                REQUIRE(replacement.HasValue());
                const auto foreign = replacement.Value()->View();
                REQUIRE_FALSE(view.SameIncarnation(foreign));
                REQUIRE(foreign.Find({1}) == entity);
                if (admission == Admission::ForeignRefresh) {
                    const auto previous = spatial.Current();
                    const std::array positions{AiScenePerceptionPosition{*entity, {}}};
                    ExpectError(runtime.PublishPerceptionAtSafePoint(foreign, previous->Revision() + 1, positions, spatial),
                                AIErrors::PerceptionSpatialStale);
                    CHECK(spatial.CurrentFor(view) == previous);
                    REQUIRE(runtime.PublishPerceptionAtSafePoint(view, previous->Revision() + 1, positions, spatial).HasValue());
                } else if (admission == Admission::ForeignActivation) {
                    int factoryCalls{};
                    fixture.state->factoryCallback = [&] {
                        ++factoryCalls;
                    };
                    ExpectError(runtime.ActivatePerceptionAtSafePoint(foreign, spatial, execution), AIErrors::PerceptionSpatialStale);
                    CHECK(factoryCalls == 0);
                    REQUIRE(activate().HasValue());
                    CHECK(factoryCalls == 1);
                } else {
                    const auto quantum = Duration::FromNanoseconds(execution.memory.fixedStep.count());
                    ExpectError(runtime.PollPerceptionAtSensePoll(foreign, spatial, 1, quantum), AIErrors::PerceptionSpatialStale);
                    CHECK(fixture.state->calls == 0);
                    REQUIRE(runtime.PollPerceptionAtSensePoll(view, spatial, 1, quantum).HasValue());
                    CHECK(fixture.state->calls == 1);
                    ExpectError(runtime.ReadPerceptionAtSafePoint(foreign, *entity), AIErrors::PerceptionSpatialStale);
                    REQUIRE(runtime.ReadPerceptionAtSafePoint(view, *entity).HasValue());
                }
                return;
            }
            if (admission == Admission::BlackboardWrite) {
                const auto capability = runtime.CapabilityAtSafePoint();
                const auto key = controller.schema->Keys().front().key;
                const auto stage = [&] {
                    auto opened = capability.BeginBlackboardWrite(agent.Value());
                    REQUIRE(opened.HasValue());
                    auto batch = std::move(opened).Value();
                    REQUIRE(batch.Stage({key, BlackboardValue{BlackboardScalarValue{true}}}).HasValue());
                    return batch;
                };
                auto pending = stage();
                unsigned rejected{};
                const auto attempt = [&] {
                    const auto result = capability.CommitBlackboardWrite(agent.Value(), std::move(pending));
                    if (result.HasError() && result.ErrorValue().code.Value() == AIErrors::SchedulerPhaseInvalid.code.Value())
                        ++rejected;
                };
                fixture.state->factoryCallback = attempt;
                REQUIRE(activate().HasValue());
                CHECK(rejected == 1);

                pending = stage();
                fixture.state->callback = attempt;
                const auto quantum = Duration::FromNanoseconds(execution.memory.fixedStep.count());
                REQUIRE(runtime.PollPerceptionAtSensePoll(view, spatial, 1, quantum).HasValue());
                CHECK(rejected == 2);

                pending = stage();
                const auto positions = [](const Runtime::RuntimeSceneView &, std::span<const Runtime::RuntimeEntityView> additions) {
                    return Result<std::vector<AiScenePerceptionPosition>>::Success({{additions.front().entity, {}}});
                };
                auto structural = runtime.MakeStructuralParticipant(descriptors, AiScenePerceptionGroupInput{spatial, {}, positions});
                REQUIRE(structural);
                const AiAgentComponent added{.agent = MakeIdentity<AgentId>(2)};
                const Runtime::RuntimeComponentSet components{.aiAgent = added, .aiController = controller.agent.controller};
                const Runtime::RuntimeEntityView addition{.entity = {view.RuntimeId(), {1, 1}}, .components = &components};
                const auto candidate = structural->Prepare(view, std::array{addition}, {});
                REQUIRE(candidate.HasValue());
                REQUIRE(candidate.Value()->ValidatePublication().HasValue());
                CHECK(rejected == 3);
                fixture.state->factoryCallback = {};
                fixture.state->callback = {};
                const auto committed = capability.CommitBlackboardWrite(agent.Value(), stage());
                REQUIRE(committed.HasValue());
                CHECK(committed.Value().changedKeyCount == 1);
                return;
            }
            if (admission == Admission::Nested) {
                fixture.state->factoryCallback = [&] {
                    ExpectError(activate(), AIErrors::PerceptionDescriptorConflict);
                    ExpectError(runtime.ReadPerceptionAtSafePoint(view, *entity), AIErrors::RuntimeUnavailable);
                };
                REQUIRE(activate().HasValue());
            } else if (admission == Admission::Rejected) {
                fixture.state->factoryCallback = [] {
                    throw std::runtime_error("test factory refused admission");
                };
                ExpectError(activate(), AIErrors::PerceptionProviderFailed);
                ExpectError(runtime.ReadPerceptionAtSafePoint(view, *entity), AIErrors::RuntimeUnavailable);
                fixture.state->factoryCallback = {};
                REQUIRE(activate().HasValue());
            } else if (admission == Admission::Shutdown) {
                fixture.state->factoryCallback = [&] {
                    runtime.BeginShutdown();
                };
                ExpectError(activate(), AIErrors::PerceptionSpatialStale);
                CHECK(fixture.state->destroyed == 1);
                ExpectError(runtime.ActiveBinding(), AIErrors::RuntimeUnavailable);
                return;
            }
            if (admission == Admission::PollShutdown) {
                fixture.state->callback = [&] {
                    runtime.BeginShutdown();
                    CHECK(fixture.state->destroyed == 0);
                };
                const auto quantum = Duration::FromNanoseconds(execution.memory.fixedStep.count());
                ExpectError(runtime.PollPerceptionAtSensePoll(view, spatial, 1, quantum), AIErrors::RuntimeUnavailable);
                CHECK(fixture.state->calls == 1);
                CHECK(fixture.state->destroyed == 1);
                ExpectError(runtime.ActiveBinding(), AIErrors::RuntimeUnavailable);
                return;
            }
            if (admission == Admission::PollNested) {
                const auto quantum = Duration::FromNanoseconds(execution.memory.fixedStep.count());
                fixture.state->callback = [&] {
                    ExpectError(runtime.PollPerceptionAtSensePoll(view, spatial, 2, quantum), AIErrors::SchedulerPhaseInvalid);
                };
                REQUIRE(runtime.PollPerceptionAtSensePoll(view, spatial, 1, quantum).HasValue());
                CHECK(fixture.state->calls == 1);
                fixture.state->callback = {};
                REQUIRE(runtime.PollPerceptionAtSensePoll(view, spatial, 2, quantum).HasValue());
                CHECK(fixture.state->calls == 2);
                return;
            }
            const auto active = runtime.CaptureAgentInspectionAtSafePoint(view, agent.Value(), {});
            REQUIRE(active.HasValue());
            REQUIRE(active.Value().senseProviders.size() == 1);
            const auto &provider = active.Value().senseProviders.front();
            CHECK(provider.sense == contract.sense.identity);
            CHECK(provider.origin == contract.sense.origin);
            CHECK(provider.requiredCapabilities == fixture.capabilities);
            CHECK(provider.available);
            CHECK(fixture.state->calls == 0);

            fixture.state->admission.store(false, std::memory_order_release);
            const auto revoked = runtime.CaptureAgentInspectionAtSafePoint(view, agent.Value(), {});
            REQUIRE(revoked.HasValue());
            REQUIRE(revoked.Value().senseProviders.size() == 1);
            CHECK_FALSE(revoked.Value().senseProviders.front().available);
            CHECK(provider.available);
            CHECK(fixture.state->calls == 0);
            prepared.Value()->Shutdown();
        }

        TEST_CASE("Custom spatial senses fence dead foreign and nested admission before gathering", "[unit][ai][sense-scene]") {
            Fixture fixture;
            AiWorkBudget budget{100};
            SECTION("native retirement") {
                fixture.state->admission.store(false, std::memory_order_release);
                ExpectError(fixture.Run(1, budget), AIErrors::RuntimeUnavailable);
                CHECK(fixture.state->calls == 0);
            }
            SECTION("cancellation") {
                fixture.cancellation.RequestCancellation();
                ExpectError(fixture.Run(1, budget), AIErrors::RuntimeUnavailable);
                CHECK(fixture.state->calls == 0);
            }
            SECTION("foreign owner") {
                bool rejected{};
                const auto view = fixture.scene->View();
                std::thread worker([&] {
                    const auto result = RunPerceptionSenseAtSensePoll(view, fixture.spatial, *fixture.instance, fixture.query, 1,
                                                                      *fixture.memory, budget, budget);
                    rejected = result.HasError() && result.ErrorValue().code.Value() == AIErrors::RuntimeUnavailable.code.Value();
                });
                worker.join();
                CHECK(rejected);
                CHECK(fixture.state->calls == 0);
            }
            SECTION("foreign Scene with the same runtime and listener IDs") {
                const Fixture replacement;
                const auto foreign = replacement.scene->View();
                REQUIRE_FALSE(fixture.scene->View().SameIncarnation(foreign));
                REQUIRE(replacement.listener == fixture.listener);
                ExpectError(RunPerceptionSenseAtSensePoll(foreign, fixture.spatial, *fixture.instance, fixture.query, 1, *fixture.memory,
                                                          budget, budget),
                            AIErrors::PerceptionSpatialStale);
                CHECK(fixture.state->calls == 0);
                CHECK(budget.Remaining() == 100);
                CHECK(fixture.memory->StoredCount() == 0);
                REQUIRE(fixture.Run(1, budget).HasValue());
                CHECK(fixture.state->calls == 1);
                return;
            }
            SECTION("nested callback") {
                fixture.state->callback = [&] {
                    AiWorkBudget nested{100};
                    ExpectError(fixture.Run(2, nested), AIErrors::RuntimeUnavailable);
                    CHECK(nested.Remaining() == 100);
                };
                REQUIRE(fixture.Run(1, budget).HasValue());
                CHECK(fixture.state->calls == 1);
                CHECK(budget.Remaining() == 93);
                return;
            }
            CHECK(budget.Remaining() == 100);
            CHECK(fixture.memory->StoredCount() == 0);
        }

        TEST_CASE("Custom spatial senses reject callback-side publication and Scene changes atomically", "[unit][ai][sense-scene]") {
            Fixture fixture;
            std::optional<Fixture> foreign;
            SECTION("publication replacement") {
                fixture.state->callback = [&] {
                    fixture.Publish(2);
                };
            }
            SECTION("the memory slot is reused for another agent generation") {
                auto replacement = fixture.binding.agent;
                ++replacement.slot.generation;
                const auto next = AIPerceptionMemory::Create(fixture.memory->SceneIncarnation(), replacement);
                REQUIRE(next.HasValue());
                fixture.state->callback = [&, memory = next.Value()] {
                    *fixture.memory = memory;
                };
            }
            SECTION("source despawn") {
                fixture.state->callback = [&] {
                    Runtime::SceneCommandBuffer commands;
                    commands.Destroy(fixture.sources[1].entity);
                    REQUIRE(fixture.scene->Commit(commands).HasValue());
                };
            }
            SECTION("publication moves to a foreign Scene with matching IDs") {
                foreign.emplace();
                REQUIRE(foreign->listener == fixture.listener);
                fixture.state->callback = [&] {
                    REQUIRE(fixture.spatial.Publish(foreign->scene->View(), 2, std::span{&foreign->spatialListener, 1}, foreign->sources)
                                .HasValue());
                };
            }
            AiWorkBudget budget{100};
            ExpectError(fixture.Run(1, budget), AIErrors::PerceptionSpatialStale);
            CHECK(fixture.state->calls == 1);
            CHECK(fixture.memory->StoredCount() == 0);
        }

        TEST_CASE("An empty custom sense poll cannot age memory after the listener owner retires", "[unit][ai][sense-scene]") {
            Fixture fixture;
            AiWorkBudget budget{100};
            REQUIRE(fixture.Run(1, budget).HasValue());
            REQUIRE(fixture.memory->StoredCount() == 2);

            CancellationSource listener;
            fixture.spatialListener.ownerCancellation = listener.Token();
            fixture.Publish(2);
            fixture.query.visibleLayers = 2;
            fixture.state->callback = [&] {
                listener.RequestCancellation();
            };
            ExpectError(fixture.Run(10000, budget), AIErrors::PerceptionSpatialStale);
            CHECK(fixture.state->calls == 2);
            const auto prior = fixture.memory->Snapshot(1, PerceptionSceneLiveness(*fixture.scene));
            REQUIRE(prior.HasValue());
            CHECK(prior.Value().count == 2);

            fixture.state->callback = {};
            fixture.spatialListener.ownerCancellation = {};
            fixture.query.visibleLayers = 1;
            fixture.Publish(3);
            const auto reacquired = fixture.Run(10001, budget);
            REQUIRE(reacquired.HasValue());
            CHECK(reacquired.Value().samples == 2);
        }

        TEST_CASE("Custom spatial sense callback failure leaves previous memory intact", "[unit][ai][sense-scene]") {
            Fixture fixture;
            AiWorkBudget budget{100};
            REQUIRE(fixture.Run(1, budget).HasValue());
            fixture.state->callback = [] {
                throw std::runtime_error("sense callback failed");
            };
            ExpectError(fixture.Run(2, budget), AIErrors::PerceptionProviderFailed);
            const auto snapshot = fixture.memory->Snapshot(2, PerceptionSceneLiveness(*fixture.scene));
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().count == 2);
            CHECK(snapshot.Value().entries[0].lastSensedTick == 1);
            CHECK(snapshot.Value().entries[1].lastSensedTick == 1);
        }

        TEST_CASE("Lua custom senses stage actual Scene memory and stop at program retirement", "[unit][ai][sense-scene][sense-lua]") {
            Fixture fixture;
            auto contract = fixture.generation->Contracts()[0];
            contract.sense.origin.kind = PerceptionDescriptorSourceKind::Script;
            contract.stimulus.origin.kind = PerceptionDescriptorSourceKind::Script;
            auto compiled = Gameplay::LuaPerceptionSenseProgram::Compile("return function(x) if x < 1500 then return true end end",
                                                                         contract, fixture.generation);
            REQUIRE(compiled.HasValue());
            auto program = std::move(compiled).Value();
            auto acquired = program->Acquire();
            REQUIRE(acquired.HasValue());
            fixture.instance = fixture.Instance(acquired.Value());
            AiWorkBudget budget{100};
            const auto first = fixture.Run(1, budget);
            REQUIRE(first.HasValue());
            CHECK(first.Value().candidates == 2);
            CHECK(first.Value().samples == 1);
            CHECK(budget.Remaining() == 93);
            CHECK(fixture.state->calls == 0);
            const auto before = fixture.memory->Snapshot(1, PerceptionSceneLiveness(*fixture.scene));
            REQUIRE(before.HasValue());
            REQUIRE(before.Value().count == 1);
            CHECK(before.Value().entries[0].lastKnownPosition == fixture.sources[0].position);
            program->Retire();
            ExpectError(fixture.Run(2, budget), AIErrors::RuntimeUnavailable);
            CHECK(budget.Remaining() == 93);
            const auto after = fixture.memory->Snapshot(2, PerceptionSceneLiveness(*fixture.scene));
            REQUIRE(after.HasValue());
            REQUIRE(after.Value().count == 1);
            CHECK(after.Value().entries[0].lastSensedTick == 1);
        }

        TEST_CASE("Lua later-candidate instruction failure preserves actual Scene memory atomically",
                  "[unit][ai][sense-scene][sense-lua]") {
            Fixture fixture;
            auto contract = fixture.generation->Contracts()[0];
            contract.sense.origin.kind = PerceptionDescriptorSourceKind::Script;
            contract.stimulus.origin.kind = PerceptionDescriptorSourceKind::Script;
            auto compiled = Gameplay::LuaPerceptionSenseProgram::Compile(R"(
                local calls = 0
                return function()
                    calls = calls + 1
                    if calls == 4 then while true do end end
                    return true
                end
            )",
                                                                         contract, fixture.generation);
            REQUIRE(compiled.HasValue());
            auto program = std::move(compiled).Value();
            auto acquired = program->Acquire();
            REQUIRE(acquired.HasValue());
            fixture.instance = fixture.Instance(acquired.Value());
            AiWorkBudget budget{100};
            REQUIRE(fixture.Run(1, budget).HasValue());
            ExpectError(fixture.Run(2, budget), AIErrors::PerceptionProviderFailed);
            CHECK_FALSE(fixture.instance->CanEvaluate());
            const auto snapshot = fixture.memory->Snapshot(2, PerceptionSceneLiveness(*fixture.scene));
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().count == 2);
            CHECK(snapshot.Value().entries[0].lastSensedTick == 1);
            CHECK(snapshot.Value().entries[1].lastSensedTick == 1);
            CHECK(fixture.state->calls == 0);
        }
    }  // namespace
}  // namespace Horo::AI
