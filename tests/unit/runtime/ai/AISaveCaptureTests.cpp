#include "AiSceneTestSupport.h"
#include "DecisionGraphCompilerTestSupport.h"
#include "Horo/AI/AISaveCapture.h"
#include "Horo/Runtime/Save/SaveErrors.h"

namespace Horo::AI {
    namespace {
        using namespace Runtime;

        /** @brief Registers the adapter with an actual Save registry and freezes the binding for the test operation. */
        SaveParticipantRegistrySnapshot BindParticipant(const std::shared_ptr<TestSupport::RestoreHarness> &harness,
                                                        const SaveParticipantId &participant, const SaveRecordId &record,
                                                        AiSaveIdentitySource identities = {}) {
            const std::weak_ptr<TestSupport::RestoreHarness> source = harness;
            const auto binding =
                BindAiSaveCapture(participant, record, 4096, std::shared_ptr<const AiSceneRuntime>{harness, &harness->runtime},
                                  [source]() -> std::optional<RuntimeSceneView> {
                const auto owner = source.lock();
                return owner ? std::optional{owner->scene->View()} : std::nullopt;
            }, std::move(identities));
            REQUIRE(binding.HasValue());
            CanonicalStateParticipantRegistry registry;
            REQUIRE(registry.Register(binding.Value().descriptor, binding.Value().adapter).HasValue());
            auto participants = registry.Snapshot();
            REQUIRE(participants.HasValue());
            return std::move(participants).Value();
        }
    }  // namespace

    TEST_CASE("Runtime Save captures the exact canonical AI owner and retains only the detached record", "[unit][ai][save]") {
        auto harness = std::make_shared<TestSupport::RestoreHarness>();
        const std::weak_ptr<TestSupport::RestoreHarness> source = harness;
        const auto participant = SaveParticipantId::Parse("horo.ai.scene").Value();
        const auto record = SaveRecordId::FromBytes({1}).Value();
        const auto participants = BindParticipant(harness, participant, record);
        const auto scene = harness->scene->View();
        RuntimeSaveCaptureProvenance provenance{CapturedStateId::FromBytes({2}).Value(),
                                                {5},
                                                scene.RuntimeId().value,
                                                scene.StructuralRevision(),
                                                participants.Generation()};
        auto limits = RuntimeSaveCaptureLimits{};
        bool accepted = true;
        SECTION("capture rejects a stale Scene revision") {
            ++provenance.sceneRevision;
            accepted = false;
        }
        SECTION("capture enforces its detached AI allocation allowance before writing") {
            limits.maximumCopiedRecordBytes = sizeof(AiAgentCanonicalState);
            accepted = false;
        }
        const auto original = harness->Capture();
        harness->StartTask();
        auto prepared = RuntimeSaveCaptureBuilder::Create(provenance, participants, limits);
        REQUIRE(prepared.HasValue());
        auto builder = std::move(prepared).Value();
        const auto captured = builder.CaptureParticipants();
        if (!accepted) {
            CHECK(captured.HasError());
            CHECK(harness->Capture() == original);
            CHECK(harness->runtime.Find(harness->handle).Value().hasRunningTask);
            return;
        }
        if (captured.HasError())
            UNSCOPED_INFO(captured.ErrorValue().message);
        REQUIRE(captured.HasValue());
        const auto sealed = builder.Seal();
        REQUIRE(sealed.HasValue());
        REQUIRE(sealed.Value().Records().size() == 1);
        const auto &saved = sealed.Value().Records().front();
        CHECK(saved.Record().record == record);
        CHECK(saved.Record().participant == participant);
        REQUIRE(saved.SegmentCount() == 1);
        CHECK(harness->runtime.Find(harness->handle).Value().hasRunningTask);
        harness.reset();
        CHECK(source.expired());
        const auto bytes = saved.Segment(0);
        const auto decoded = DecodeAiCanonicalStateRecord({reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()}, 4096);
        REQUIRE(decoded.HasValue());
        CHECK(decoded.Value() == original);
    }

    TEST_CASE("AI Save rejects owner retirement during persistent identity lookup", "[unit][ai][save]") {
        auto harness = std::make_shared<TestSupport::RestoreHarness>(true);
        const auto participant = SaveParticipantId::Parse("horo.ai.scene").Value();
        const auto record = SaveRecordId::FromBytes({1}).Value();
        bool retireScene{};
        SECTION("the Scene loses a referenced entity") {
            retireScene = true;
        }
        SECTION("the AI owner shuts down") {}
        const auto participants = BindParticipant(harness, participant, record, [&](const RuntimeSceneView &view) {
            const auto identity = PersistentEntityId::FromBytes({5}).Value();
            const std::array records{
                PersistentEntityRecord{identity, {1}, AuthoredPersistentEntityProvenance{{7}, {2}}, PersistentEntityDisposition::Live}};
            const std::array bindings{PersistentEntityRuntimeBinding{identity, {1}, harness->fixtures.back().owner}};
            auto map = PersistentEntityIdentityMap::Create(view.RuntimeId(), records, bindings);
            if (retireScene) {
                SceneCommandBuffer commands;
                commands.Destroy(harness->fixtures.back().owner);
                CHECK(harness->scene->Commit(commands).HasValue());
            } else {
                harness->runtime.BeginShutdown();
            }
            return map;
        });
        const auto scene = harness->scene->View();
        const RuntimeSaveCaptureProvenance provenance{CapturedStateId::FromBytes({2}).Value(),
                                                      {5},
                                                      scene.RuntimeId().value,
                                                      scene.StructuralRevision(),
                                                      participants.Generation()};
        auto prepared = RuntimeSaveCaptureBuilder::Create(provenance, participants, {});
        REQUIRE(prepared.HasValue());
        auto builder = std::move(prepared).Value();
        TestSupport::ExpectError(builder.CaptureParticipants(), SaveErrors::CaptureContextInvalid);
        CHECK(builder.Seal().HasError());
    }

    TEST_CASE("AI Save rejects retired behavior providers before restoring active agents", "[unit][ai][save][restore]") {
        DecisionGraphTestSupport::Fixture graph;
        const std::array sources{DecisionGraphTestSupport::TaskTree(11)};
        const auto plan = graph.Compile(sources, 11);
        auto fixture = TestSupport::MakeFixture(1, 11, 7, 0);
        fixture.descriptor.cookedPlan = plan;
        fixture.descriptor.decisionPlan = plan->Graphs()[plan->Occurrences().front().plan].bindings;
        fixture.descriptor.decisionAsset = plan->Root();
        fixture.agent.controller->decisionAsset = plan->Root();
        fixture.descriptor.blackboardSchema = graph.schema;
        fixture.agent.controller->blackboardSchema = graph.schema->Identity();
        SceneDefinitionBuilder builder{{7}, {1}};
        builder.Add({.object = {1}, .components = {.aiAgent = fixture.agent.agent, .aiController = fixture.agent.controller}});
        const auto definition = std::move(builder).Build();
        REQUIRE(definition.HasValue());
        auto scene = RuntimeScene::Create(definition.Value(), fixture.binding.scene);
        REQUIRE(scene.HasValue());
        const auto view = scene.Value()->View();
        auto runtime = AiSceneRuntime::Create().Value();
        auto publication = TestSupport::Publish(runtime, fixture);
        const auto handle = runtime.Snapshot().Value().Agents().front().handle;
        const auto bytes = EncodeAiCanonicalStateRecord(runtime.CaptureCanonicalState(view).Value(), 4096);
        REQUIRE(bytes.HasValue());
        const auto saved = DecodeAiCanonicalStateRecord(bytes.Value(), 4096);
        REQUIRE(saved.HasValue());
        REQUIRE(runtime.StartTaskAtSafePoint(handle, TestSupport::MakeIdentity<TaskId>(42)).HasValue());

        SECTION("disabled agents do not need an executable provider") {
            auto inactive = saved.Value();
            inactive.agents.front().state = AiCanonicalAgentState::Disabled;
            inactive.agents.front().controller->blackboard.reset();
            graph.admission->store(false);
            auto staged = runtime.PrepareRestoreAtSafePoint(view, fixture.binding, inactive);
            REQUIRE(staged.HasValue());
            REQUIRE(runtime.CommitRestoreAtSafePoint(std::move(staged).Value()).HasValue());
            CHECK(runtime.CaptureCanonicalState(view).Value() == inactive);
            return;
        }
        SECTION("retirement before preparation") {
            graph.admission->store(false);
            TestSupport::ExpectError(runtime.PrepareRestoreAtSafePoint(view, fixture.binding, saved.Value()),
                                     AIErrors::ControllerDescriptorIncompatible);
        }
        SECTION("retirement between staging and publication") {
            auto staged = runtime.PrepareRestoreAtSafePoint(view, fixture.binding, saved.Value());
            REQUIRE(staged.HasValue());
            graph.admission->store(false);
            TestSupport::ExpectError(runtime.CommitRestoreAtSafePoint(std::move(staged).Value()),
                                     AIErrors::ControllerDescriptorIncompatible);
        }
        CHECK(runtime.Find(handle).Value().hasRunningTask);
        CHECK(runtime.CaptureCanonicalState(view).Value() == saved.Value());
    }

    TEST_CASE("Scene owner publishes decoded AI together with its reconstructed Scene", "[unit][ai][save][restore]") {
        const auto fixture = TestSupport::MakeFixture(1, 91, 91, 0, 2);
        const std::array controllers{fixture.descriptor};
        auto runtime = AiSceneRuntime::Create().Value();
        RuntimeSceneService scenes{{91}};
        std::shared_ptr<const AiCanonicalState> selected;
        auto source = [&selected](const RuntimeSceneView &) {
            return Result<AiSceneRestoredPopulation>::Success({selected, {}});
        };
        REQUIRE(scenes.AddActivationParticipant(std::make_unique<AiSceneActivationParticipant>(runtime, controllers, std::nullopt, source))
                    .HasValue());
        CancellationSource cancellation;
        REQUIRE(scenes.Startup(cancellation.Token()).HasValue());
        SceneDefinitionBuilder builder{{1}, {1}};
        builder.Add({.object = {1}, .components = {.aiAgent = fixture.agent.agent, .aiController = fixture.agent.controller}});
        const auto definition = std::move(builder).Build();
        REQUIRE(definition.HasValue());
        const auto commit = [&](std::uint64_t frame) {
            REQUIRE(scenes.QueuePreparation(definition.Value()).HasValue());
            REQUIRE(
                scenes.OnPhase(RuntimePhase::CommitDeferredLifecycleChanges, {.frameNumber = frame, .cancellation = cancellation.Token()})
                    .HasValue());
        };
        commit(1);
        REQUIRE_FALSE(scenes.TakeOperationError());
        const auto before = scenes.ActiveScene();
        REQUIRE(before);
        const auto handle = runtime.Snapshot().Value().Agents().front().handle;
        REQUIRE(runtime.StartTaskAtSafePoint(handle, TestSupport::MakeIdentity<TaskId>(42)).HasValue());

        auto changed = runtime.CaptureCanonicalState(*before).Value();
        auto &value = TestSupport::RestoreHarness::Blackboard(changed).entries.front().value;
        value = BlackboardValue{BlackboardScalarValue{true}};
        const auto encoded = EncodeAiCanonicalStateRecord(changed, 4096);
        REQUIRE(encoded.HasValue());
        auto decoded = DecodeAiCanonicalStateRecord(encoded.Value(), 4096);
        REQUIRE(decoded.HasValue());
        selected = std::make_shared<const AiCanonicalState>();
        TestSupport::ExpectError(scenes.QueuePreparation(definition.Value()), AIErrors::CanonicalStateInvalid);
        CHECK(scenes.ActiveScene()->SameIncarnation(*before));
        CHECK(runtime.Find(handle).Value().hasRunningTask);

        selected = std::make_shared<const AiCanonicalState>(std::move(decoded).Value());
        commit(3);
        REQUIRE_FALSE(scenes.TakeOperationError());
        const auto after = scenes.ActiveScene();
        REQUIRE(after);
        CHECK_FALSE(after->SameIncarnation(*before));
        const auto captured = runtime.CaptureCanonicalState(*after);
        REQUIRE(captured.HasValue());
        CHECK(captured.Value() == changed);
        CHECK(runtime.Find(handle).HasError());
        scenes.Shutdown();
    }

    TEST_CASE("AI Save resolves durable entity generations without trusting the original Scene slots", "[unit][ai][save][restore]") {
        TestSupport::RestoreHarness source{true};
        const auto saved = source.Capture();
        const auto identity = PersistentEntityId::FromBytes({5}).Value();
        constexpr std::uint64_t generation = 3;
        const auto encoded = EncodeAiCanonicalStateRecord(saved, 4096, [&](const BlackboardStoredEntityReference &reference) {
            CHECK(reference.sceneIncarnation == source.scene->View().RuntimeId().value);
            return Result<AiSavedEntityReference>::Success({identity.Bytes(), generation});
        });
        REQUIRE(encoded.HasValue());
        REQUIRE(ValidateAiCanonicalStateRecord(encoded.Value(), 4096, AiCanonicalReferenceRecordVersion).HasValue());
        CHECK(ValidateAiCanonicalStateRecord(encoded.Value(), 4096, AiCanonicalRecordVersion).HasError());
        CHECK(DecodeAiCanonicalStateRecord(encoded.Value(), 4096).HasError());

        SceneDefinitionBuilder builder{{31}, {1}};
        builder.Add({.object = {9}});
        const auto definition = std::move(builder).Build();
        REQUIRE(definition.HasValue());
        const auto target = RuntimeScene::Create(definition.Value(), {25});
        REQUIRE(target.HasValue());
        const auto scene = target.Value()->View();
        const auto entity = scene.Find({9});
        REQUIRE(entity);
        std::uint64_t destinationGeneration = generation;
        SECTION("remaps the saved reference to the new entity slot") {}
        SECTION("a retired durable generation rejects the entire record") {
            ++destinationGeneration;
        }
        const std::array records{PersistentEntityRecord{identity,
                                                        {destinationGeneration},
                                                        AuthoredPersistentEntityProvenance{{31}, {9}},
                                                        PersistentEntityDisposition::Live}};
        const std::array bindings{PersistentEntityRuntimeBinding{identity, {destinationGeneration}, *entity}};
        const auto map = PersistentEntityIdentityMap::Create(scene.RuntimeId(), records, bindings);
        REQUIRE(map.HasValue());
        const auto decoded = DecodeAiSavePopulation(encoded.Value(), 4096, scene, map.Value());
        if (destinationGeneration != generation) {
            CHECK(decoded.HasError());
            return;
        }
        REQUIRE(decoded.HasValue());
        const auto &entry = decoded.Value().agents.front().controller->blackboard->entries.front();
        REQUIRE(entry.value);
        const auto expected = BlackboardStoredEntityReference{scene.RuntimeId().value, entity->entity.index, entity->entity.generation};
        CHECK(std::get<BlackboardStoredEntityReference>(std::get<BlackboardScalarValue>(*entry.value)) == expected);
    }
}  // namespace Horo::AI
