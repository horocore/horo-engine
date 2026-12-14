#include "../../unit/runtime/ai/AITaskSchedulerTestSupport.h"
#include "CommittedSceneAssets.h"
#include "DecisionGraphCompilerTestSupport.h"
#include "HeadlessCookedDecisionAdmission.h"
#include "HeadlessNetworkServices.h"
#include "HeadlessReducedPopulation.h"
#include "HeadlessSceneLoadBoundary.h"
#include "Horo/AI/EnvironmentQueryGenerators.h"
#include "Horo/AI/EnvironmentQuerySourceCodec.h"
#include "Horo/Application/ProjectAiSettings.h"
#include "OwnedTestDirectory.h"
#include "PhysicsSceneActivationTestSupport.h"
#include "assets/AssetCookOutputFixture.h"

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <thread>
#include <utility>

namespace {
    using namespace Horo;
    using namespace Horo::Application::Internal;
    using namespace std::chrono_literals;

    TEST_CASE("Headless reduced transfers retire only suspended independent agents", "[gameplay][decision][reduced-population]") {
        using namespace AI;
        using namespace WorldStreaming;
        const auto origin = OriginFrame::Create({OriginFrameId::Create(7).Value(), OriginFrameRevision::Create(1).Value(),
                                                 OriginGeneration::Create(1).Value()},
                                                Math::WorldCoordinate64::FromMillimeters(1'000'000, 0, 0));
        REQUIRE(origin.HasValue());
        const auto binding = AI::TestSupport::MakeFixture(20, 21, 7, 0);
        const auto identity = binding.agent.agent.agent;
        constexpr Runtime::SceneObjectId Anchor{2}, Member{3}, Child{4};
        Runtime::SceneDefinitionBuilder sceneBuilder{{7}, {1}};
        sceneBuilder.Add({.object = Anchor});
        const auto root = std::move(sceneBuilder).Build();
        REQUIRE(root.HasValue());
        Runtime::SceneDefinitionBuilder populationBuilder{{8}, {1}};
        Runtime::RuntimeEntityDefinition entry{.object = Member,
                                               .components = {.aiAgent = binding.agent.agent, .aiController = binding.agent.controller}};
        entry.localTransform.translation.x = 1;
        populationBuilder.Add(std::move(entry));
        auto authored = std::move(populationBuilder).Build();
        REQUIRE(authored.HasValue());
        auto settings = AiTaskSchedulerSettings{.maximumAgents = 4,
                                                .evaluationsPerTick = 4,
                                                .mode = AiSchedulingMode::BestEffort,
                                                .simulationProfile = AiDecisionSimulationProfile{1000, 2000, 3000, 2, 1}};
        auto provider =
            HeadlessReducedPopulation::Create({std::make_shared<const Runtime::RuntimeSceneDefinition>(std::move(authored).Value()), 1},
                                              root.Value(), Anchor, *settings.simulationProfile, origin.Value());
        REQUIRE(provider.HasValue());
        auto reduced = std::move(provider).Value();
        JobSystem jobs{{1, 4}};
        Assets::AssetRegistry registry;
        REQUIRE(registry.Publish(std::vector<Assets::AssetRecord>{}).status == Assets::AssetRegistryBuildStatus::Complete);
        Assets::MemoryAssetProvider assets;
        Assets::AssetLoadService loads{jobs, assets};
        auto runtime = std::move(AiSceneRuntime::Create()).Value();
        Runtime::RuntimeSceneService scenes{registry, loads, {}, {7}};
        const std::array descriptors{binding.descriptor};
        REQUIRE(scenes.AddActivationParticipant(std::make_unique<AiSceneActivationParticipant>(runtime, descriptors)).HasValue());
        auto participant =
            runtime.MakeReducedPopulationStructuralParticipant(descriptors, reduced.population,
                                                               [&](const Runtime::RuntimeSceneView &view, const Runtime::EntityRef entity) {
            return CaptureProjectSceneWorldPosition(view, entity, origin.Value().Origin());
        });
        REQUIRE(participant.HasValue());
        auto guarded = reduced.GuardStructuralParticipant(std::move(participant).Value());
        const auto *guard = guarded.get();
        REQUIRE(scenes.AddStructuralParticipant(std::move(guarded)).HasValue());
        const CancellationToken cancellation;
        REQUIRE(scenes.Startup(cancellation).HasValue());
        REQUIRE(scenes.QueuePreparation(root.Value()).HasValue());
        std::uint64_t frame{};
        const auto commit = [&] {
            REQUIRE(
                scenes
                    .OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, {.frameNumber = ++frame, .cancellation = cancellation})
                    .HasValue());
            REQUIRE(reduced.ReconcilePublication().HasValue());
        };
        commit();
        REQUIRE(runtime.ConfigureTaskSchedulerAtSafePoint(jobs, settings).HasValue());
        const auto scheduler = runtime.TaskSchedulerAtSafePoint().Value();
        const Runtime::SceneStructuralAdmission admission{{7}, registry.Snapshot().Revision(), {}};
        const auto anchor = origin.Value().Origin();
        const auto initialView = scenes.ActiveScene();
        REQUIRE(initialView);
        const std::array baseline{Runtime::SceneBaselinePreparationView{*reduced.definition, {}}};
        CHECK(guard->ValidateBaselines(*initialView, baseline).HasError());
        const auto assertRejected = [&](Runtime::RuntimeEntityCreateInfo info) {
            const auto revision = scenes.ActiveScene()->StructuralRevision();
            Runtime::SceneCommandBuffer commands;
            REQUIRE(commands.CreateGroup({{.info = std::move(info)}}, {}, admission).HasValue());
            const auto queued = scenes.QueueTrackedStructuralCommands(std::move(commands));
            REQUIRE(queued.HasValue());
            commit();
            REQUIRE(queued.Value()->Failure());
            CHECK(queued.Value()->Failure()->code.Value() == AIErrors::SceneActivationInvalid.code.Value());
            CHECK(scenes.ActiveScene()->StructuralRevision() == revision);
            CHECK_FALSE(scenes.ActiveScene()->Find(Member));
            CHECK(runtime.CapabilityAtSafePoint().ResolveAgent(identity).HasError());
        };
        assertRejected({.authoredObject = Child, .components = {.aiAgent = binding.agent.agent, .aiController = binding.agent.controller}});
        assertRejected({.authoredObject = Member});
        auto otherController = binding.agent.controller.value();
        otherController.enabled = false;
        assertRejected({.authoredObject = Member, .components = {.aiAgent = binding.agent.agent, .aiController = otherController}});
        REQUIRE(reduced.QueuePromotions(scenes, origin.Value(), anchor, 1, admission).HasValue());
        commit();
        const auto capability = runtime.CapabilityAtSafePoint();
        const auto handle = capability.ResolveAgent(identity);
        REQUIRE(handle.HasValue());
        const auto entity = capability.ResolveAgentOwner(handle.Value());
        REQUIRE(entity.HasValue());
        const auto image = std::make_shared<const int>(0);
        REQUIRE(scheduler->Register(handle.Value(), identity, {}, image, std::make_shared<SchedulerTestSupport::Probe>()).HasValue());
        const auto moveAnchor = [&](const float x) {
            const auto anchorEntity = scenes.ActiveScene()->Find(Anchor);
            REQUIRE(anchorEntity);
            Runtime::SceneCommandBuffer movement;
            Math::Transform transform;
            transform.translation.x = x;
            movement.SetLocalTransform(*anchorEntity, transform);
            REQUIRE(scenes.QueueStructuralCommands(std::move(movement)).HasValue());
            commit();
        };
        const auto demote = [&] {
            const auto view = scenes.ActiveScene();
            REQUIRE(view);
            const auto anchorEntity = view->Find(Anchor);
            REQUIRE(anchorEntity);
            const auto anchorPose = CaptureProjectSceneWorldPosition(*view, *anchorEntity, anchor);
            REQUIRE(anchorPose.HasValue());
            const std::array handles{handle.Value()};
            const auto outside = [&](const Runtime::EntityRef member) {
                const auto pose = CaptureProjectSceneWorldPosition(*view, member, anchor);
                REQUIRE(pose.HasValue());
                const auto distance = pose.Value().Millimeters()[0] - anchorPose.Value().Millimeters()[0];
                return distance < -3000 || distance > 3000;
            };
            REQUIRE(reduced.QueueDemotions(scenes, *view, handles, *scheduler, capability, admission, outside).HasValue());
        };
        const auto tick = [&](std::uint64_t value) {
            REQUIRE(scheduler->EvaluateAtDecision(value).HasValue());
            REQUIRE(scheduler->CommitAtIntentDispatch(value).HasValue());
        };
        moveAnchor(10);
        REQUIRE(scheduler->SetRelevanceAtSafePoint(handle.Value(), {.anchorDistanceMillimeters = 9000}).HasValue());
        tick(1);
        demote();
        CHECK_FALSE(reduced.pending);
        tick(2);
        moveAnchor(0);
        demote();
        CHECK_FALSE(reduced.pending);

        moveAnchor(10);
        Runtime::SceneCommandBuffer attach;
        static_cast<void>(attach.Create({.parent = entity.Value(), .authoredObject = Child}));
        REQUIRE(scenes.QueueStructuralCommands(std::move(attach)).HasValue());
        commit();
        demote();
        CHECK_FALSE(reduced.pending);
        const auto child = scenes.ActiveScene()->Find(Child);
        REQUIRE(child);
        Runtime::SceneCommandBuffer detach;
        detach.Destroy(*child);
        REQUIRE(scenes.QueueStructuralCommands(std::move(detach)).HasValue());
        commit();

        demote();
        REQUIRE(reduced.pending);
        CHECK(capability.ResolveAgent(identity).HasValue());
        commit();
        CHECK_FALSE(scenes.ActiveScene()->Find(Member));
        CHECK(capability.ResolveAgent(identity).HasError());
        std::array<AiReducedAgent, 1> row{};
        REQUIRE(reduced.population->EvaluatePromotions(anchor.Millimeters(), row).Value() == 1);
        CHECK(row.front().positionMillimeters[0] == 1'001'000);
        moveAnchor(0);
        REQUIRE(reduced.QueuePromotions(scenes, origin.Value(), anchor, 1, admission).HasValue());
        commit();
        const auto next = capability.ResolveAgent(identity);
        REQUIRE(next.HasValue());
        CHECK(next.Value() != handle.Value());
        scenes.Shutdown();
    }

    /** @brief Gates a real deterministic provider to observe owned pending/cancellation paths.
     * @details Only atomics cross the provider worker/owner/releaser lanes; all lanes join before fixture destruction.
     */
    class FencedAssetProvider final : public Assets::IAssetProvider {
    public:
        Result<bool> Exists(Assets::AssetId id, const CancellationToken &cancellation) const override {
            return memory.Exists(id, cancellation);
        }

        Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &cancellation) const override {
            active.store(true, std::memory_order_release);
            entered.store(true, std::memory_order_release);
            while (!released.load(std::memory_order_acquire) && !cancellation.IsCancellationRequested())
                std::this_thread::sleep_for(1ms);
            cancelled.store(cancellation.IsCancellationRequested(), std::memory_order_release);
            auto result = memory.Load(id, cancellation);
            active.store(false, std::memory_order_release);
            return result;
        }

        Assets::MemoryAssetProvider memory;
        mutable std::atomic<bool> entered{};
        mutable std::atomic<bool> active{};
        mutable std::atomic<bool> cancelled{};
        std::atomic<bool> released{};
    };

    /** @brief Starts actual workers before asset services and keeps them alive until all private Scene handles join. */
    struct LoadFixture final {
        Assets::AssetId asset{Physics::Asset(79)};
        Assets::AssetTypeId type{Physics::AssetType()};
        Assets::AssetRegistry registry;
        FencedAssetProvider provider;
        JobSystem jobs{JobSystemConfig{1, 16}};
        Assets::AssetLoadService loads{jobs, provider};
        Runtime::RuntimeSceneService scene{registry, loads, {}, Runtime::SceneRuntimeId{71}};

        LoadFixture() {
            REQUIRE(jobs.WorkerCount() > 0);
            REQUIRE(registry.Publish({Physics::Record(asset, type)}).status == Assets::AssetRegistryBuildStatus::Complete);
            provider.memory.Insert(asset, {1, 3, 7});
        }

        ~LoadFixture() {
            scene.Shutdown();
            loads.Shutdown();
            jobs.Shutdown(ShutdownPolicy::Drain);
        }

        LoadFixture(const LoadFixture &) = delete;
        LoadFixture &operator=(const LoadFixture &) = delete;
        LoadFixture(LoadFixture &&) = delete;
        LoadFixture &operator=(LoadFixture &&) = delete;

        Runtime::RuntimeSceneDefinition Definition() const {
            Runtime::SceneDefinitionBuilder builder{{7}, {1}};
            builder.Add({.object = {9}});
            REQUIRE(builder.RequireAsset({asset, type}).HasValue());
            auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            return std::move(definition).Value();
        }
    };

    bool AwaitProvider(const FencedAssetProvider &provider) {
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!provider.entered.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        return provider.entered.load(std::memory_order_acquire);
    }

    TEST_CASE("Headless load boundary waits for actual required asset readiness on an already running executor", "[scene][host][load]") {
        LoadFixture fixture;
        bool observedPending{};
        std::jthread release{[&] {
            observedPending = AwaitProvider(fixture.provider);
            fixture.provider.released.store(true, std::memory_order_release);
        }};
        const auto loaded =
            PrepareHeadlessSceneAtLoadBoundary(fixture.scene, fixture.Definition(), {{}, std::chrono::steady_clock::now() + 3s});
        release.join();
        REQUIRE(observedPending);
        REQUIRE(loaded.HasValue());
        CHECK(loaded.Value().RuntimeId() == Runtime::SceneRuntimeId{71});
        const auto resident = loaded.Value().FindAsset(fixture.asset);
        REQUIRE(resident.has_value());
        REQUIRE(resident->bytes.size() == 3);
        CHECK(resident->bytes[2] == 7);
        CHECK_FALSE(fixture.provider.active.load());
        CHECK_FALSE(fixture.provider.cancelled.load());
    }

    TEST_CASE("Headless load cancellation joins only the private candidate's actual pending asset work", "[scene][host][load]") {
        LoadFixture fixture;
        CancellationSource cancellation;
        bool observedPending{};
        std::jthread cancel{[&] {
            observedPending = AwaitProvider(fixture.provider);
            cancellation.RequestCancellation();
        }};
        const auto loaded = PrepareHeadlessSceneAtLoadBoundary(fixture.scene, fixture.Definition(),
                                                               {cancellation.Token(), std::chrono::steady_clock::now() + 3s});
        cancel.join();
        REQUIRE(observedPending);
        REQUIRE(loaded.HasError());
        CHECK(loaded.ErrorValue().code.Value() == HeadlessSceneLoadErrors::Cancelled.code.Value());
        CHECK_FALSE(fixture.scene.ActiveScene().has_value());
        CHECK_FALSE(fixture.provider.active.load());
        CHECK(fixture.provider.cancelled.load());
    }

    TEST_CASE("Headless load deadline preserves its primary classification through owned asset cancellation", "[scene][host][load]") {
        LoadFixture fixture;
        const auto loaded =
            PrepareHeadlessSceneAtLoadBoundary(fixture.scene, fixture.Definition(), {{}, std::chrono::steady_clock::now() + 100ms});
        REQUIRE(loaded.HasError());
        CHECK(loaded.ErrorValue().code.Value() == HeadlessSceneLoadErrors::Deadline.code.Value());
        CHECK_FALSE(fixture.scene.ActiveScene().has_value());
        CHECK_FALSE(fixture.provider.active.load());
        if (fixture.provider.entered.load())
            CHECK(fixture.provider.cancelled.load());
    }

    TEST_CASE("Headless load preserves the actual provider error and leaves an independently active Scene intact", "[scene][host][load]") {
        LoadFixture fixture;
        Runtime::RuntimeSceneService old{Runtime::SceneRuntimeId{69}};
        REQUIRE(old.Startup({}).HasValue());
        REQUIRE(old.QueuePreparation(Physics::Definition()).HasValue());
        const CancellationToken token;
        const Runtime::FrameContext frame{.frameNumber = 1, .cancellation = token};
        REQUIRE(old.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, frame).HasValue());
        REQUIRE(old.ActiveScene().has_value());
        const auto previous = *old.ActiveScene();
        fixture.provider.memory.Remove(fixture.asset);
        fixture.provider.released.store(true);
        const auto expected = fixture.provider.memory.Load(fixture.asset, {});
        REQUIRE(expected.HasError());
        const auto loaded =
            PrepareHeadlessSceneAtLoadBoundary(fixture.scene, fixture.Definition(), {{}, std::chrono::steady_clock::now() + 3s});
        REQUIRE(loaded.HasError());
        CHECK(loaded.ErrorValue().code.Value() == expected.ErrorValue().code.Value());
        CHECK(loaded.ErrorValue().domain.Value() == expected.ErrorValue().domain.Value());
        CHECK(loaded.ErrorValue().message == expected.ErrorValue().message);
        CHECK_FALSE(fixture.scene.ActiveScene().has_value());
        CHECK_FALSE(fixture.provider.active.load());
        REQUIRE(old.ActiveScene().has_value());
        CHECK(old.ActiveScene()->RuntimeId() == previous.RuntimeId());
        CHECK(previous.Find({1}).has_value());
        old.Shutdown();
    }

    TEST_CASE("Headless expired and cancelled load budgets reject before starting required asset work", "[scene][host][load]") {
        for (const bool cancelled : {false, true}) {
            LoadFixture fixture;
            CancellationSource cancellation;
            if (cancelled)
                cancellation.RequestCancellation();
            const auto deadline = std::chrono::steady_clock::now() + (cancelled ? 3s : -1s);
            const auto loaded = PrepareHeadlessSceneAtLoadBoundary(fixture.scene, fixture.Definition(), {cancellation.Token(), deadline});
            REQUIRE(loaded.HasError());
            CHECK(loaded.ErrorValue().code.Value() ==
                  (cancelled ? HeadlessSceneLoadErrors::Cancelled.code.Value() : HeadlessSceneLoadErrors::Deadline.code.Value()));
            CHECK_FALSE(fixture.provider.entered.load());
            CHECK_FALSE(fixture.scene.ActiveScene().has_value());
        }
    }

    TEST_CASE("Headless cooked controller admission verifies query outputs against its committed generation", "[gameplay][decision][eqs]") {
        using namespace AI;
        namespace Decisions = AI::DecisionGraphTestSupport;
        namespace Output = Assets::OutputTestSupport;
        Decisions::Fixture fixture;
        const auto key = Decisions::MakeIdentity<BlackboardKeyId>(43);
        const auto queryId = Decisions::MakeIdentity<QueryId>(44);
        const auto resultId = Decisions::MakeIdentity<QueryResultSchemaId>(45);
        const auto registry = CaptureBuiltinQuerySchema();
        REQUIRE(registry.HasValue());
        const auto stage = Decisions::MakeIdentity<QueryStageId>(46);
        const bool authoredPoints = GENERATE(false, true);
        const std::array points{Math::WorldCoordinate64::FromMillimeters(-2400, 20, 1800),
                                Math::WorldCoordinate64::FromMillimeters(8200, 0, 0)};
        const auto query = authoredPoints ? CreateBuiltinAuthoredPointQuery(queryId, stage, resultId, "Authored positions", points, 8)
                                          : CreateBuiltinLatticeQuery(queryId, stage, resultId, "Test positions",
                                                                      {.stepMillimeters = 500, .outerSteps = 1}, 8);
        REQUIRE(query.HasValue());
        const std::array keys{
            BlackboardKeyDescriptor{.key = key, .kind = BlackboardValueKind::WorldCoordinate, .presence = BlackboardKeyPresence::Optional}};
        auto schema = BlackboardSchema::Capture({.identity = Decisions::SchemaId(), .keys = keys});
        REQUIRE(schema.HasValue());
        fixture.schema = std::make_shared<const BlackboardSchema>(std::move(schema).Value());
        const auto &result = query.Value().ResultSchema();
        const BehaviorTreeQueryOutput output{queryId, result.id, result.version, result.itemType, key, 10};
        auto registration = Decisions::Registration(fixture.probe);
        registration.contract.properties.emplace_back(Decisions::MakeIdentity<BehaviorTreePropertyId>(47), "output",
                                                      BehaviorTreePropertyKind::QueryOutput, output);
        auto providers = DecisionNodeGeneration::Capture({&registration, 1}, fixture.admission);
        REQUIRE(providers.HasValue());
        fixture.providers = std::move(providers).Value();
        auto task = Decisions::TreeNode(2, DecisionControlKind::Task);
        task.properties = registration.contract.properties;
        task.requirements = {{.key = key,
                              .kind = BlackboardValueKind::WorldCoordinate,
                              .access = BlackboardKeyAccess::ReadWrite,
                              .source = Decisions::Location()}};
        auto graph = Decisions::Tree(1, {Decisions::TreeNode(1, DecisionControlKind::Root), task}, {Decisions::Edge(1, 1, 2)});
        graph.executionTask = Decisions::MakeIdentity<TaskId>(48);
        const auto compiled = DecisionGraphCompiler::Compile(graph.asset, std::span{&graph, 1}, fixture.Environment());
        REQUIRE(compiled.HasValue());
        for (const auto &diagnostic : compiled.Value().validation.Diagnostics())
            UNSCOPED_INFO(diagnostic.message);
        REQUIRE(compiled.Value().plan);
        const AiControllerDescriptor controller{.controller = Decisions::MakeIdentity<ControllerTypeId>(49),
                                                .decisionAsset = graph.asset,
                                                .decisionKind = DecisionPlanKind::BehaviorTree,
                                                .blackboardSchema = fixture.schema};
        const std::array catalog{controller};
        const auto decision = DecisionPlanCodec::EncodeCooked(*compiled.Value().plan);
        REQUIRE(decision.HasValue());
        const auto payload = EnvironmentQueryCookedCodec::Encode(query.Value(), registry.Value());
        REQUIRE(payload.HasValue());

        const bool available = GENERATE(true, false);
        const auto decisionId = Assets::AssetId::FromBytes({103});
        const auto queryAsset = Assets::AssetId::FromBytes({104});
        const auto policyAsset = Assets::AssetId::FromBytes({105});
        const auto decisionType = Assets::AssetTypeId::Parse(DecisionAssetType(DecisionPlanKind::BehaviorTree)).Value();
        const auto queryType = Assets::AssetTypeId::Parse(EnvironmentQuerySourceAssetType).Value();
        const auto target = Output::Target("headless-null");
        std::vector<Assets::AssetCookManifestEntry> manifest;
        std::vector<std::vector<std::uint8_t>> artifacts;
        std::vector<Assets::AssetRecord> records;
        const auto add = [&](Assets::AssetId id, const auto &type, const auto &bytes, std::string_view path) {
            auto encoded = Assets::EncodeCookedArtifact(
                {.id = id, .type = type, .target = target, .payloadDigest = Output::DigestOf(bytes), .payload = bytes});
            REQUIRE(encoded.HasValue());
            manifest.push_back({id, type, id.ToString() + ".cooked", Output::DigestOf(encoded.Value())});
            artifacts.push_back(std::move(encoded).Value());
            records.push_back({id, type, ProjectPath::Parse(path).Value(), ProjectPath::Parse(std::string{path} + ".horo").Value()});
        };
        add(decisionId, decisionType, decision.Value(), "assets/decision.horo_bt");
        if (available)
            add(queryAsset, queryType, payload.Value(), "assets/tactics.horo_eqs");
        AiCapabilityDescriptorRegistry taskRegistry;
        REQUIRE(taskRegistry.Register({graph.executionTask}).HasValue());
        const auto tasks = taskRegistry.Freeze();
        const auto policyTarget = Decisions::MakeIdentity<LocalPolicyTargetId>(51);
        const LocalPolicyCookTarget policyProfile{policyTarget, true, sizeof(LocalLearnedPolicy), 8};
        const std::array policyTargets{policyTarget};
        const std::array policyFeatures{Decisions::MakeIdentity<LocalPolicyFeatureId>(52)};
        const std::array<std::int16_t, 1> weights{-2};
        const std::array rows{LocalPolicyRowSource{graph.executionTask, 2, weights}};
        const auto model =
            LocalLearnedPolicy::Cook({Decisions::MakeIdentity<LocalPolicyModelId>(53), 1, policyTargets, policyFeatures, rows},
                                     policyProfile, tasks, fixture.schema->Identity());
        REQUIRE(model.HasValue());
        const auto encoded = model.Value().EncodeCooked();
        REQUIRE(encoded.HasValue());
        add(policyAsset, Assets::AssetTypeId::Parse(LocalPolicyAssetType).Value(), encoded.Value(), "assets/tactics.horo_policy");
        Horo::Tests::OwnedTestDirectory directory{"headless-query-admission"};
        REQUIRE(Output::PublishFixture(directory.Path(), target, manifest, artifacts).HasValue());
        Assets::AssetRegistry assets;
        REQUIRE(assets.Publish(std::move(records)).status == Assets::AssetRegistryBuildStatus::Complete);
        const auto committed = CommittedSceneAssets::Capture(NativeDurableFileSystem{}, {directory.Path(), target}, assets.Snapshot());
        REQUIRE(committed.HasValue());
        Runtime::SceneDefinitionBuilder builder{{7}, {1}};
        builder.Add({.object = {8}, .localTransform = {.translation = {2, 0, 0}}});
        Runtime::RuntimeEntityDefinition querier{.object = {9},
                                                 .parent = Runtime::SceneObjectId{8},
                                                 .localTransform = {.translation = {0.5F, 0, 0}}};
        const auto identity = Decisions::MakeIdentity<AgentId>(50);
        querier.components.aiAgent = AiAgentComponent{.agent = identity};
        querier.components.aiController = AiControllerComponent{.controller = controller.controller,
                                                                .decisionAsset = graph.asset,
                                                                .blackboardSchema = fixture.schema->Identity()};
        builder.Add(querier);
        auto scene = std::move(builder).Build();
        REQUIRE(scene.HasValue());
        const auto limits = Prefab::PrefabLimitProfile::Create({});
        REQUIRE(limits.HasValue());
        const CookedSceneLocalPolicySelection policy{policyAsset, policyProfile, tasks, fixture.schema->Identity()};
        const HeadlessCookedDecisionInput
            input{.committed = *committed.Value(),
                  .environment = fixture.Environment(),
                  .bindings = {{controller.controller, decisionId, {}, std::make_shared<const CookedSceneLocalPolicySelection>(policy)}},
                  .querySchema = std::make_shared<const QuerySchemaRegistry>(registry.Value())};
        CookedSceneLocalPolicyCatalog policies;
        const auto admitted = AdmitHeadlessCookedControllers(catalog, scene.Value(), input, limits.Value(), {}, nullptr, &policies);
        if (available) {
            REQUIRE(admitted.HasValue());
            REQUIRE(admitted.Value().size() == 1);
            CHECK(admitted.Value().front().cookedPlan->Root() == graph.asset);
            REQUIRE(policies.contains(controller.controller));
            const auto prior = policies.at(controller.controller);
            CHECK(prior->model->Digest() == model.Value().Digest());
            CHECK(AdmitHeadlessCookedControllers(catalog, scene.Value(), input, limits.Value(), {}).HasError());
            const auto requireRejected = [&](const CookedSceneLocalPolicySelection &invalid, const ErrorCodeDescriptor &expected) {
                auto rejectedInput = input;
                rejectedInput.bindings.front().localPolicy = std::make_shared<const CookedSceneLocalPolicySelection>(invalid);
                const auto rejected =
                    AdmitHeadlessCookedControllers(catalog, scene.Value(), rejectedInput, limits.Value(), {}, nullptr, &policies);
                REQUIRE(rejected.HasError());
                CHECK(rejected.ErrorValue().code.Value() == expected.code.Value());
                CHECK(policies.at(controller.controller) == prior);
            };
            auto wrong = policy;
            wrong.artifact = queryAsset;
            requireRejected(wrong, AIErrors::DecisionAssetActivationInvalid);
            wrong = policy;
            wrong.target.id = Decisions::MakeIdentity<LocalPolicyTargetId>(54);
            requireRejected(wrong, AIErrors::CapabilityUnavailable);
            wrong = policy;
            wrong.tasks = {};
            requireRejected(wrong, AIErrors::TaskContextInvalid);
            wrong = policy;
            wrong.blackboard = Decisions::MakeIdentity<BlackboardSchemaId>(55);
            requireRejected(wrong, AIErrors::DecisionAssetSchemaInvalid);
        } else {
            REQUIRE(admitted.HasError());
            CHECK(admitted.ErrorValue().code.Value() == AIErrors::EnvironmentQueryDescriptorUnavailable.code.Value());
            CHECK(policies.empty());
        }
        CHECK(fixture.probe.factories == 0);
#if HORO_TEST_PHYSICS_NATIVE
        if (available) {
            using namespace Network;
            const auto mode = GENERATE(NetworkProjectRole::Standalone, NetworkProjectRole::ListenServer);
            JobSystem jobs{{1, 8}};
            Assets::AssetLoadService loads{jobs, committed.Value()->SceneProvider()};
            const HeadlessSceneLoadBoundary load{{}, std::chrono::steady_clock::now() + std::chrono::seconds{5}};
            auto execution = input;
            execution.execution.emplace(AiSceneCookedDecisionExecution{jobs, {}, {}});
            Gameplay::GameplayReplicationAdmissionPolicy replication;
            replication.inventory.completeness = NetworkReplicationInventoryCompleteness::Complete;
            auto composed =
                ComposeHeadlessSceneNetworkServices(std::make_shared<const Runtime::RuntimeSceneDefinition>(std::move(scene).Value()),
                                                    {.mode = Physics::PhysicsRuntimeMode::Canonical,
                                                     .settings = Physics::Settings(),
                                                     .registry = assets,
                                                     .loads = loads,
                                                     .load = load,
                                                     .aiControllers = catalog,
                                                     .cookedDecisions =
                                                         std::make_shared<const HeadlessCookedDecisionInput>(std::move(execution))},
                                                    {}, std::nullopt, replication);
            REQUIRE(composed.HasValue());
            const auto service = [&](NetworkModeServiceKind kind, NetworkModeWorldKind world, Runtime::SceneRuntimeId sceneId) {
                return composed.Value().factories.services[static_cast<std::size_t>(kind)]({kind, mode, {}, world, sceneId});
            };
            const auto authority =
                mode == NetworkProjectRole::Standalone ? NetworkModeWorldKind::Standalone : NetworkModeWorldKind::AuthorityServer;
            auto sceneService = service(NetworkModeServiceKind::Scene, authority, {7});
            REQUIRE(sceneService.HasValue());
            REQUIRE(sceneService.Value()->Prepare().HasValue());
            auto physics = service(NetworkModeServiceKind::Physics, authority, {7});
            REQUIRE(physics.HasValue());
            REQUIRE(physics.Value()->Prepare().HasValue());
            REQUIRE(physics.Value()->Activate().HasValue());
            const auto before = InspectHeadlessDecisionValue(*physics.Value(), identity, key);
            REQUIRE(before.HasValue());
            CHECK_FALSE(before.Value());
            for (std::uint64_t tick = 1; tick <= 5; ++tick) {
                const auto frame = physics.Value()->RunFixedTick({tick, Duration::FromNanoseconds(16'666'667), {}});
                if (frame.HasError())
                    UNSCOPED_INFO(frame.ErrorValue().message);
                REQUIRE(frame.HasValue());
            }
            const auto after = InspectHeadlessDecisionValue(*physics.Value(), identity, key);
            const auto diagnostic = InspectHeadlessDecisionFailure(*physics.Value());
            REQUIRE(diagnostic.HasValue());
            CHECK_FALSE(diagnostic.Value());
            REQUIRE(after.HasValue());
            REQUIRE(after.Value());
            const auto &winner = std::get<Math::WorldCoordinate64>(std::get<BlackboardScalarValue>(*after.Value()));
            CHECK(winner == (authoredPoints ? points.front() : Math::WorldCoordinate64::FromMillimeters(2000, 0, -500)));
            CHECK(fixture.probe.factories == 0);
            if (mode == NetworkProjectRole::ListenServer) {
                auto client = service(NetworkModeServiceKind::Scene, NetworkModeWorldKind::Client, {8});
                REQUIRE(client.HasValue());
                REQUIRE(client.Value()->Prepare().HasValue());
                const auto replica = InspectHeadlessScene(*client.Value());
                REQUIRE(replica);
                CHECK(replica->RuntimeId() == Runtime::SceneRuntimeId{8});
                const auto clientValue = InspectHeadlessDecisionValue(*client.Value(), identity, key);
                REQUIRE(clientValue.HasError());
                CHECK(clientValue.ErrorValue().code.Value() == AIErrors::RuntimeUnavailable.code.Value());
                const auto unchanged = InspectHeadlessDecisionValue(*physics.Value(), identity, key);
                REQUIRE(unchanged.HasValue());
                CHECK(unchanged.Value() == after.Value());
                client.Value()->Shutdown();
            }
            physics.Value()->Shutdown();
            sceneService.Value()->Shutdown();
            CHECK(InspectHeadlessDecisionValue(*physics.Value(), identity, key).HasError());
            CHECK(InspectHeadlessDecisionFailure(*physics.Value()).HasError());
        }
#endif
    }
#if HORO_TEST_PHYSICS_NATIVE
    TEST_CASE("Headless fixed ticks apply the authored model from the committed Scene generation", "[gameplay][decision][local-policy]") {
        using namespace AI;
        using namespace Network;
        namespace Decision = AI::DecisionGraphTestSupport;
        namespace Output = Assets::OutputTestSupport;
        const bool outOfRange = GENERATE(false, true);
        enum class Relevance {
            None,
            Injected,
            AuthoredAnchor,
            MissingAnchor,
            ReducedPopulation
        };
        const auto relevanceMode = GENERATE(Relevance::None, Relevance::Injected, Relevance::AuthoredAnchor, Relevance::MissingAnchor,
                                            Relevance::ReducedPopulation);
        const Runtime::SceneObjectId anchorId{10};
        const Runtime::SceneObjectId nearAgentId{11};
        const Runtime::SceneObjectId farAgentId{12};
        const Runtime::SceneObjectId nextNearAgentId{13};
        const bool reducedPopulation = relevanceMode == Relevance::ReducedPopulation;
        const bool authoredAnchor =
            relevanceMode == Relevance::AuthoredAnchor || relevanceMode == Relevance::MissingAnchor || reducedPopulation;
        Decision::Fixture fixture;
        const auto score = Decision::MakeIdentity<BlackboardKeyId>(101);
        const auto feature = Decision::MakeIdentity<BlackboardKeyId>(102);
        const std::array keys{BlackboardKeyDescriptor{.key = score,
                                                      .kind = BlackboardValueKind::Scalar,
                                                      .defaultValue = BlackboardValue{BlackboardScalarValue{0.5}}},
                              BlackboardKeyDescriptor{.key = feature,
                                                      .kind = BlackboardValueKind::SignedInteger,
                                                      .defaultValue =
                                                          BlackboardValue{BlackboardScalarValue{std::int64_t{outOfRange ? 32768 : 12}}}}};
        auto schema = BlackboardSchema::Capture({.identity = Decision::SchemaId(), .keys = keys});
        REQUIRE(schema.HasValue());
        fixture.schema = std::make_shared<const BlackboardSchema>(std::move(schema).Value());

        const auto fallback = Decision::MakeIdentity<TaskId>(20);
        const auto learned = Decision::MakeIdentity<TaskId>(21);
        UtilityDecisionSource utility{.root = Decision::Node(1),
                                      .requirements = {
                                          {.key = score, .kind = BlackboardValueKind::Scalar, .source = Decision::Location()}}};
        const auto addAction = [&](const std::uint64_t index, const TaskId task, const double priority) {
            const auto id = Decision::Node(index);
            utility.options.push_back(
                {.option = {id, task, priority, 0, {{.key = score}}},
                 .provider = {.id = id, .type = Decision::Type(501), .descriptorVersion = {1, 1}, .source = Decision::Location()}});
        };
        addAction(2, fallback, 1);
        addAction(3, learned, 0.5);
        const DecisionGraphSource source{Decision::Graph(1),   1,
                                         Decision::SchemaId(), {1, 1},
                                         Decision::Location(), Decision::MakeIdentity<TaskId>(9000),
                                         std::move(utility)};
        const auto plan = fixture.Compile(std::span{&source, 1}, 1);
        const auto graph = DecisionPlanCodec::EncodeCooked(*plan);
        REQUIRE(graph.HasValue());
        const auto controller = Decision::MakeIdentity<ControllerTypeId>(3);
        const auto identity = Decision::MakeIdentity<AgentId>(50);
        const auto sceneId = Output::Id("00000000-0000-0000-0000-000000000011");
        const auto graphId = Output::Id("00000000-0000-0000-0000-000000000012");
        const auto modelId = Output::Id("00000000-0000-0000-0000-000000000042");
        const auto reducedId = Output::Id("00000000-0000-0000-0000-000000000043");
        const auto target = Output::Target("headless-null");
        Runtime::SceneDefinitionBuilder authored{SceneCook::SceneDefinitionIdForAsset(sceneId), {1}};
        Runtime::RuntimeEntityDefinition actor{.object = {9}};
        actor.components.aiAgent = AiAgentComponent{.agent = identity};
        actor.components.aiController = AiControllerComponent{.controller = controller,
                                                              .decisionAsset = source.asset,
                                                              .blackboardSchema = Decision::SchemaId(),
                                                              .decisionKind = DecisionPlanKind::Utility};
        authored.Add(actor);
        if (relevanceMode == Relevance::AuthoredAnchor || reducedPopulation) {
            Runtime::RuntimeEntityDefinition anchor{.object = anchorId};
            anchor.localTransform.translation.x = reducedPopulation ? 0 : 31;
            authored.Add(anchor);
        }
        const auto definition = std::move(authored).Build();
        REQUIRE(definition.HasValue());
        const auto scene = SceneCook::EncodeCookedSceneDefinition(definition.Value());
        REQUIRE(scene.HasValue());

        const Application::ProjectSourceDocument project{
            .aiSettingsSource =
                R"({"schemaVersion":1,"localPolicy":{"packageTarget":"headless-null","interpreter":"int16-linear-v1",
                "interpreterTarget":7,"maximumModelBytes":4096,"maximumWorkUnits":128,"blackboardSchema":100,"tasks":[21],
                "controllers":[{"controller":3,"artifact":"00000000-0000-0000-0000-000000000042","featureKeys":[102]}]}})"};
        const auto settings = Application::ResolveProjectAiSettings(project);
        REQUIRE(settings.HasValue());
        REQUIRE(settings.Value());
        REQUIRE(settings.Value()->LocalPolicy());
        const auto &policy = *settings.Value()->LocalPolicy();
        const std::array targets{policy.target.id};
        const std::array features{Decision::MakeIdentity<LocalPolicyFeatureId>(1)};
        const std::array<std::int16_t, 1> weights{1};
        const std::array rows{LocalPolicyRowSource{learned, 0, weights}};
        const auto model = LocalLearnedPolicy::Cook({Decision::MakeIdentity<LocalPolicyModelId>(1), 1, targets, features, rows},
                                                    policy.target, policy.tasks, policy.blackboard);
        REQUIRE(model.HasValue());
        const auto payload = model.Value().EncodeCooked();
        REQUIRE(payload.HasValue());

        std::vector<Assets::AssetCookManifestEntry> manifest;
        std::vector<std::vector<std::uint8_t>> artifacts;
        std::vector<Assets::AssetRecord> records;
        const auto addAsset = [&](const Assets::AssetId asset, const std::string_view kind, const std::string_view path,
                                  const std::vector<std::uint8_t> &bytes) {
            const auto type = Assets::AssetTypeId::Parse(kind).Value();
            auto envelope = Assets::EncodeCookedArtifact(
                {.id = asset, .type = type, .target = target, .payloadDigest = Output::DigestOf(bytes), .payload = bytes});
            REQUIRE(envelope.HasValue());
            manifest.push_back({asset, type, asset.ToString() + ".cooked", Output::DigestOf(envelope.Value())});
            artifacts.push_back(std::move(envelope).Value());
            records.push_back({asset, type, ProjectPath::Parse(path).Value(), ProjectPath::Parse(std::string{path} + ".horo").Value()});
        };
        addAsset(sceneId, "core.scene", "Assets/guard.horoasset", scene.Value());
        addAsset(graphId, DecisionAssetType(DecisionPlanKind::Utility), "Assets/guard.horo_utility", graph.Value());
        addAsset(modelId, LocalPolicyAssetType, "Assets/guard.horo_policy", payload.Value());
        if (reducedPopulation) {
            Runtime::SceneDefinitionBuilder catalogue{SceneCook::SceneDefinitionIdForAsset(reducedId), {1}};
            const auto addAgent = [&](const Runtime::SceneObjectId object, const float x) {
                auto entry = actor;
                entry.object = object;
                entry.components.aiAgent->agent = Decision::MakeIdentity<AgentId>(object.value);
                entry.localTransform.translation.x = x;
                catalogue.Add(std::move(entry));
            };
            addAgent(nearAgentId, 1);
            addAgent(farAgentId, 100);
            addAgent(nextNearAgentId, 2);
            constexpr std::uint64_t firstDistant = 1000;
            constexpr std::uint64_t distantCount = 4093;
            for (std::uint64_t object = firstDistant; object < firstDistant + distantCount; ++object)
                addAgent({object}, 100);
            const auto built = std::move(catalogue).Build();
            REQUIRE(built.HasValue());
            const auto encoded = SceneCook::EncodeCookedSceneDefinition(built.Value());
            REQUIRE(encoded.HasValue());
            addAsset(reducedId, "core.scene", "Assets/population.horoasset", encoded.Value());
        }
        Horo::Tests::OwnedTestDirectory directory{"headless-local-policy"};
        REQUIRE(Output::PublishFixture(directory.Path(), target, manifest, artifacts).HasValue());
        Assets::AssetRegistry registry;
        REQUIRE(registry.Publish(std::move(records)).status == Assets::AssetRegistryBuildStatus::Complete);
        const auto committed = CommittedSceneAssets::Capture(NativeDurableFileSystem{}, {directory.Path(), target}, registry.Snapshot());
        REQUIRE(committed.HasValue());
        auto decoded = committed.Value()->DecodeScene(sceneId);
        REQUIRE(decoded.HasValue());
        std::optional<HeadlessReducedPopulationSelection> reduced;
        if (reducedPopulation) {
            auto catalogue = committed.Value()->DecodeScene(reducedId);
            REQUIRE(catalogue.HasValue());
            reduced.emplace(std::make_shared<const Runtime::RuntimeSceneDefinition>(std::move(catalogue).Value()), 1);
        }
        const std::array requested{CookedDecisionSceneBinding{controller, graphId}};
        auto bindings = ConfigureSceneLocalPolicies(requested, &policy, target);
        REQUIRE(bindings.HasValue());
        if (!outOfRange && relevanceMode == Relevance::None) {
            const auto limits = Prefab::PrefabLimitProfile::Create({}).Value();
            const auto environment = fixture.Environment();
            CookedSceneLocalPolicyCatalog models;
            const auto admit = [&](const auto &selected) {
                return AdmitCookedSceneControllers({}, decoded.Value(), {*committed.Value(), environment, selected}, limits, {}, nullptr,
                                                   &models);
            };
            REQUIRE(admit(bindings.Value()).HasValue());
            const auto initial = models.at(controller);
            for (auto keys : {std::vector{score}, std::vector{feature, feature}}) {
                auto rejected = bindings.Value();
                auto selection = *rejected.front().localPolicy;
                selection.featureKeys = std::move(keys);
                rejected.front().localPolicy = std::make_shared<const CookedSceneLocalPolicySelection>(std::move(selection));
                const auto result = admit(rejected);
                REQUIRE(result.HasError());
                CHECK(result.ErrorValue().code.Value() == AIErrors::DecisionAssetSchemaInvalid.code.Value());
                CHECK(models.at(controller) == initial);
            }
        }

        JobSystem jobs{{1, 8}};
        Assets::AssetLoadService loads{jobs, committed.Value()->SceneProvider()};
        const HeadlessSceneLoadBoundary load{{}, std::chrono::steady_clock::now() + 5s};
        Gameplay::GameplayReplicationAdmissionPolicy replication;
        replication.inventory.completeness = NetworkReplicationInventoryCompleteness::Complete;
        AiSceneCookedDecisionExecution execution{jobs, {}, {}};
        std::array observations{HeadlessDecisionRelevance{identity, {.anchorDistanceMillimeters = 31'000}},
                                HeadlessDecisionRelevance{identity, {.gameplayPinned = true}}};
        HeadlessDecisionRelevanceSource relevance;
        if (relevanceMode != Relevance::None) {
            execution.scheduler.mode = AiSchedulingMode::BestEffort;
            execution.scheduler.simulationProfile = AiDecisionSimulationProfile{10'000, 20'000, 30'000, 2, 1};
        }
        if (relevanceMode == Relevance::Injected) {
            relevance = [&](const Runtime::RuntimeSceneView &scene, const std::uint64_t tick) {
                CHECK(scene.IsCurrent());
                CHECK(scene.RuntimeId() == Runtime::SceneRuntimeId{7});
                const std::span<const HeadlessDecisionRelevance> facts{observations};
                if (tick <= 2)
                    return Result<std::span<const HeadlessDecisionRelevance>>::Success(facts.first(1));
                if (tick == 3)
                    return Result<std::span<const HeadlessDecisionRelevance>>::Success(facts.last(1));
                return Result<std::span<const HeadlessDecisionRelevance>>::Success(facts);
            };
        }
        auto composed =
            ComposeHeadlessSceneNetworkServices(std::make_shared<const Runtime::RuntimeSceneDefinition>(std::move(decoded).Value()),
                                                {.mode = Physics::PhysicsRuntimeMode::Canonical,
                                                 .settings = Physics::Settings(),
                                                 .registry = registry,
                                                 .loads = loads,
                                                 .load = load,
                                                 .cookedDecisions = std::make_shared<const HeadlessCookedDecisionInput>(
                                                     HeadlessCookedDecisionInput{.committed = *committed.Value(),
                                                                                 .environment = fixture.Environment(),
                                                                                 .bindings = std::move(bindings).Value(),
                                                                                 .execution = execution,
                                                                                 .relevance = std::move(relevance),
                                                                                 .simulationAnchor =
                                                                                     authoredAnchor ? anchorId : Runtime::SceneObjectId{},
                                                                                 .reducedPopulation = std::move(reduced)})},
                                                {}, std::nullopt, replication);
        REQUIRE(composed.HasValue());
        const auto service = [&](const NetworkModeServiceKind kind) {
            return composed.Value().factories.services[static_cast<std::size_t>(kind)](
                {kind, NetworkProjectRole::Standalone, {}, NetworkModeWorldKind::Standalone, {7}});
        };
        auto world = service(NetworkModeServiceKind::Scene);
        REQUIRE(world.HasValue());
        const auto prepared = world.Value()->Prepare();
        if (prepared.HasError())
            UNSCOPED_INFO(prepared.ErrorValue().message);
        REQUIRE(prepared.HasValue());
        auto physics = service(NetworkModeServiceKind::Physics);
        REQUIRE(physics.HasValue());
        REQUIRE(physics.Value()->Prepare().HasValue());
        REQUIRE(physics.Value()->Activate().HasValue());
        CHECK(fixture.probe.starts == 0);
        const auto runTick = [&](const std::uint64_t tick) {
            const auto step = physics.Value()->RunFixedTick({tick, Duration::FromNanoseconds(16'666'667), {}});
            if (step.HasError())
                UNSCOPED_INFO(step.ErrorValue().message);
            REQUIRE(step.HasValue());
        };
        runTick(1);
        runTick(2);
        REQUIRE_FALSE(fixture.probe.calls.empty());
        CHECK(fixture.probe.calls.front() == "start:" + std::to_string((outOfRange ? fallback : learned).Value()));
        CHECK(fixture.probe.starts == 1);
        if (relevanceMode == Relevance::Injected) {
            CHECK(fixture.probe.resumes == 0);
            runTick(3);
            CHECK(fixture.probe.starts == 2);
            CHECK(fixture.probe.resumes == 0);
            const auto duplicate = physics.Value()->RunFixedTick({4, Duration::FromNanoseconds(16'666'667), {}});
            REQUIRE(duplicate.HasError());
            CHECK(duplicate.ErrorValue().code.Value() == AIErrors::SchedulerPolicyInvalid.code.Value());
            CHECK(fixture.probe.resumes == 0);
        } else if (relevanceMode == Relevance::AuthoredAnchor) {
            CHECK(fixture.probe.resumes == 0);
        } else {
            CHECK(fixture.probe.resumes == 1);
        }
        const auto value = InspectHeadlessDecisionValue(*physics.Value(), identity, feature);
        REQUIRE(value.HasValue());
        REQUIRE(value.Value());
        CHECK(*value.Value() == BlackboardValue{BlackboardScalarValue{std::int64_t{outOfRange ? 32768 : 12}}});
        const auto diagnostic = InspectHeadlessDecisionFailure(*physics.Value());
        REQUIRE(diagnostic.HasValue());
        CHECK_FALSE(diagnostic.Value());
        if (reducedPopulation) {
            REQUIRE(InspectHeadlessScene(*world.Value()));
            CHECK(InspectHeadlessScene(*world.Value())->SlotCount() == 2);
            CHECK_FALSE(InspectHeadlessScene(*world.Value())->Find(nearAgentId));
            const auto promoted = physics.Value()->RunPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges);
            if (promoted.HasError())
                UNSCOPED_INFO(promoted.ErrorValue().message);
            REQUIRE(promoted.HasValue());
            REQUIRE(InspectHeadlessScene(*world.Value()));
            CHECK(InspectHeadlessScene(*world.Value())->SlotCount() == 3);
            CHECK(InspectHeadlessScene(*world.Value())->Find(nearAgentId));
            CHECK_FALSE(InspectHeadlessScene(*world.Value())->Find(farAgentId));
            CHECK_FALSE(InspectHeadlessScene(*world.Value())->Find(nextNearAgentId));
            runTick(3);
            CHECK(fixture.probe.starts == 2);
            REQUIRE(physics.Value()->RunPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges).HasValue());
            REQUIRE(InspectHeadlessScene(*world.Value()));
            CHECK(InspectHeadlessScene(*world.Value())->SlotCount() == 4);
            CHECK(InspectHeadlessScene(*world.Value())->Find(nextNearAgentId));
            CHECK_FALSE(InspectHeadlessScene(*world.Value())->Find(farAgentId));
        }
        physics.Value()->Shutdown();
        world.Value()->Shutdown();
    }
#endif
}  // namespace
