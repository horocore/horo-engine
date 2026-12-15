#include "AiSceneTestSupport.h"
#include "AllocationProbe.h"
#include "Horo/AI/AiReducedPopulation.h"
#include "Horo/Assets/AssetProvider.h"
#include "Horo/Assets/AssetRegistry.h"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <limits>
#include <thread>

namespace Horo::AI {
    namespace {
        TEST_CASE("Reduced population proposes a bounded batch without constructing full agents", "[ai][reduced-population]") {
            constexpr std::size_t count = 65'536;
            std::vector<AiReducedAgent> rows;
            rows.reserve(count);
            for (std::size_t id = 1; id <= count; ++id)
                rows.push_back({AgentId::Create(id).Value(), {25, 0, -25}});
            rows.front().positionMillimeters[0] = std::numeric_limits<std::int64_t>::max();

            auto created = AiReducedPopulation::Create({count, 2, 25}, rows);
            REQUIRE(created.HasValue());
            auto &population = created.Value();
            std::array<AiReducedAgent, 2> output{};
            CHECK(population.EvaluatePromotions({0, 0, 0}, {}).HasError());
            const auto evaluated = population.EvaluatePromotions({0, 0, 0}, output);
            REQUIRE(evaluated.HasValue());
            CHECK(evaluated.Value() == output.size());
            CHECK(output.front().agent == rows[1].agent);
            CHECK(output.back().agent == rows[2].agent);
            const std::array farAnchor{std::numeric_limits<std::int64_t>::min(), std::int64_t{0}, std::int64_t{0}};
            for (const bool reusedSelection : {false, true}) {
                using Clock = std::chrono::steady_clock;
                const Tests::AllocationProbe::ScopedMeasurement measurement;
                const auto start = Clock::now();
                const auto far = population.EvaluatePromotions(farAnchor, output);
                const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
                const auto allocations = measurement.Snapshot();
                CAPTURE(count, reusedSelection, elapsed.count());
                REQUIRE(far.HasValue());
                CHECK(far.Value() == 0);
                CHECK(allocations.requests == 0);
                CHECK(allocations.requestedBytes == 0);
            }
            CHECK(population.EvaluatePromotions({0, 0, 0}, output).Value() == output.size());
            CHECK(output.front().agent == rows[1].agent);
        }

        TEST_CASE("Reduced population transfers identity only when its transaction publishes", "[ai][reduced-population]") {
            const auto first = AgentId::Create(1).Value();
            const auto second = AgentId::Create(2).Value();
            const auto missing = AgentId::Create(3).Value();
            const std::array rows{AiReducedAgent{first, {1, 0, 0}}, AiReducedAgent{second, {2, 0, 0}}};
            auto created = AiReducedPopulation::Create({rows.size(), 2, 10}, rows);
            REQUIRE(created.HasValue());
            auto &population = created.Value();
            std::array<AiReducedAgent, 2> output{};
            const std::array invalid{first, missing};
            CHECK(population.PrepareTransition(invalid, {}).HasError());
            CHECK(population.PrepareTransition(std::span{&first, 1}, rows).HasError());
            auto stale = population.PrepareTransition(std::span{&second, 1}, {});
            REQUIRE(stale.HasValue());
            {
                auto candidate = population.PrepareTransition(std::span{&first, 1}, {});
                REQUIRE(candidate.HasValue());
                REQUIRE(candidate.Value().ValidatePublication().HasValue());
            }
            CHECK(population.EvaluatePromotions({0, 0, 0}, output).Value() == 2);
            output = {};
            CHECK(population.EvaluatePromotions({0, 0, 0}, output).Value() == 2);
            CHECK(output.front().agent == first);
            CHECK(output.back().agent == second);

            auto promote = population.PrepareTransition(std::span{&first, 1}, {});
            REQUIRE(promote.HasValue());
            REQUIRE(promote.Value().Publish().HasValue());
            CHECK(stale.Value().Publish().HasError());
            CHECK(promote.Value().Publish().HasError());
            CHECK(population.EvaluatePromotions({0, 0, 0}, output).Value() == 1);
            CHECK(output.front().agent == second);

            const AiReducedAgent demoted{first, {10, 4, -2}};
            auto swap = population.PrepareTransition(std::span{&second, 1}, std::span{&demoted, 1});
            REQUIRE(swap.HasValue());
            bool rejectedOnForeignLane = false;
            std::thread foreign([&] {
                rejectedOnForeignLane = swap.Value().Publish().HasError();
            });
            foreign.join();
            CHECK(rejectedOnForeignLane);
            REQUIRE(swap.Value().Publish().HasValue());
            CHECK(population.EvaluatePromotions({0, 0, 0}, output).Value() == 1);
            CHECK(output.front().agent == first);
            CHECK(output.front().positionMillimeters == demoted.positionMillimeters);
        }

        TEST_CASE("Reduced transfers enforce the batch limit before sampling authoritative poses", "[ai][reduced-population][scene]") {
            TestSupport::RestoreHarness fixture;
            const auto &agents = fixture.fixtures;
            const std::array manifest{AiReducedAgent{agents[0].agent.agent.agent, {}}, AiReducedAgent{agents[1].agent.agent.agent, {}}};
            auto created = AiReducedPopulation::Create({2, 1, 5000}, manifest);
            REQUIRE(created.HasValue());
            auto population = std::make_shared<AiReducedPopulation>(std::move(created).Value());
            for (const auto &row : manifest) {
                auto promotion = population->PrepareTransition(std::span{&row.agent, 1}, {});
                REQUIRE(promotion.HasValue());
                REQUIRE(promotion.Value().Publish().HasValue());
            }
            std::size_t poseReads{};
            const std::array descriptors{agents.front().descriptor};
            auto participant =
                fixture.runtime.MakeReducedPopulationStructuralParticipant(descriptors, population,
                                                                           [&](const Runtime::RuntimeSceneView &, Runtime::EntityRef) {
                ++poseReads;
                return Result<Math::WorldCoordinate64>::Success(Math::WorldCoordinate64::FromMillimeters(0, 0, 0));
            });
            REQUIRE(participant.HasValue());
            const std::array retiring{agents[0].owner, agents[1].owner};
            const auto view = fixture.scene->View();
            const auto oversized = participant.Value()->Prepare(view, {}, retiring);
            TestSupport::ExpectError(oversized, AIErrors::TaskCapacityExceeded);
            CHECK(poseReads == 0);
            std::array<AiReducedAgent, 1> nearby{};
            CHECK(population->EvaluatePromotions({}, nearby).Value() == 0);
            const auto admitted = participant.Value()->Prepare(view, {}, std::span{retiring}.first(1));
            REQUIRE(admitted.HasValue());
            REQUIRE(admitted.Value()->ValidatePublication().HasValue());
            CHECK(poseReads == 1);
        }

        TEST_CASE("Reduced transfers refuse a manifest created on another lane", "[ai][reduced-population][scene]") {
            auto runtime = std::move(AiSceneRuntime::Create({.maximumAgents = 1})).Value();
            std::shared_ptr<AiReducedPopulation> population;
            std::thread owner([&] {
                auto created = AiReducedPopulation::Create({1, 1, 5000}, {});
                if (created.HasValue())
                    population = std::make_shared<AiReducedPopulation>(std::move(created).Value());
            });
            owner.join();
            REQUIRE(population);
            const auto position = [](const Runtime::RuntimeSceneView &, Runtime::EntityRef) {
                return Result<Math::WorldCoordinate64>::Success(Math::WorldCoordinate64::FromMillimeters(0, 0, 0));
            };
            const auto structural = runtime.MakeReducedPopulationStructuralParticipant({}, population, position);
            REQUIRE(structural.HasError());
            CHECK(structural.ErrorValue().code.Value() == AIErrors::SceneActivationInvalid.code.Value());
        }

        TEST_CASE("Scene structural publication transfers a reduced identity with its canonical AI", "[ai][reduced-population][scene]") {
            auto runtime = std::move(AiSceneRuntime::Create({.maximumAgents = 1})).Value();
            const auto fixture = TestSupport::MakeFixture(10, 20, 30, 0);
            const auto identity = fixture.agent.agent.agent;
            const std::array manifest{AiReducedAgent{identity, {1000, 0, 0}}};
            auto created = AiReducedPopulation::Create({1, 1, 5000}, manifest);
            REQUIRE(created.HasValue());
            auto population = std::make_shared<AiReducedPopulation>(std::move(created).Value());
            bool allowDemotion = false;
            std::optional<AiReducedPopulation> replacementPopulation;
            JobSystem jobs{{1, 4}};
            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish(std::vector<Assets::AssetRecord>{}).status == Assets::AssetRegistryBuildStatus::Complete);
            Assets::MemoryAssetProvider assets;
            Assets::AssetLoadService loads{jobs, assets};
            Runtime::RuntimeSceneService scenes{registry, loads, {}, {30}};
            const std::array descriptors{fixture.descriptor};
            REQUIRE(scenes.AddActivationParticipant(std::make_unique<AiSceneActivationParticipant>(runtime, descriptors)).HasValue());
            auto structural = runtime.MakeReducedPopulationStructuralParticipant(descriptors, population,
                                                                                 [&](const Runtime::RuntimeSceneView &scene,
                                                                                     const Runtime::EntityRef entity) {
                using Output = Result<Math::WorldCoordinate64>;
                if (!allowDemotion)
                    return Output::Failure(MakeError(AIErrors::CapabilityUnavailable));
                if (replacementPopulation)
                    std::swap(*population, *replacementPopulation);
                const auto view = scene.Get(entity);
                REQUIRE(view.HasValue());
                REQUIRE(view.Value().localTransform);
                return Output::Success(
                    Math::WorldCoordinate64::FromMillimeters(static_cast<std::int64_t>(view.Value().localTransform->translation.x * 1000),
                                                             0, 0));
            });
            REQUIRE(structural.HasValue());
            REQUIRE(scenes.AddStructuralParticipant(std::move(structural).Value()).HasValue());
            const CancellationToken cancellation;
            REQUIRE(scenes.Startup(cancellation).HasValue());
            const auto definition = Runtime::SceneDefinitionBuilder{{30}, {1}}.Build();
            REQUIRE(definition.HasValue());
            REQUIRE(scenes.QueuePreparation(definition.Value()).HasValue());
            std::uint64_t frame{};
            const auto advance = [&] {
                REQUIRE(scenes
                            .OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges,
                                     {.frameNumber = ++frame, .cancellation = cancellation})
                            .HasValue());
            };
            advance();
            const auto admission = [&] {
                const auto view = scenes.ActiveScene();
                REQUIRE(view);
                return Runtime::SceneStructuralAdmission{view->RuntimeId(), registry.Snapshot().Revision(), cancellation};
            };
            const auto commit = [&](Runtime::SceneCommandBuffer commands) {
                auto queued = scenes.QueueTrackedStructuralCommands(std::move(commands));
                REQUIRE(queued.HasValue());
                advance();
                REQUIRE(queued.Value()->Complete());
                return std::move(queued).Value();
            };
            const auto promote = [&] {
                Runtime::SceneCommandBuffer commands;
                Runtime::RuntimeEntityGroupEntry added{
                    .info = {.authoredObject = Runtime::SceneObjectId{9},
                             .components = {.aiAgent = fixture.agent.agent, .aiController = fixture.agent.controller}}};
                added.info.localTransform.translation.x = 2;
                const auto queued = commands.CreateGroup({std::move(added)}, {}, admission());
                if (queued.HasError())
                    UNSCOPED_INFO(queued.ErrorValue().message);
                REQUIRE(queued.HasValue());
                return commit(std::move(commands));
            };
            std::array<AiReducedAgent, 1> nearby{};
            CHECK(runtime.LimitStructuralAdditionsAtSafePoint(2).Value() == 1);
            CHECK(population->EvaluatePromotions({0, 0, 0}, nearby).Value() == 1);
            REQUIRE(promote()->ResultValue());
            CHECK(runtime.LimitStructuralAdditionsAtSafePoint(2).Value() == 0);
            CHECK(population->EvaluatePromotions({0, 0, 0}, nearby).Value() == 0);
            const auto scene = scenes.ActiveScene();
            REQUIRE(scene);
            const auto entity = scene->Find({9});
            REQUIRE(entity);
            const auto capability = runtime.CapabilityAtSafePoint();
            const auto canonical = capability.ResolveAgent(identity);
            REQUIRE(canonical.HasValue());
            const auto demote = [&] {
                Runtime::SceneCommandBuffer commands;
                REQUIRE(commands.DestroyGroup({*entity}, admission()).HasValue());
                return commit(std::move(commands));
            };
            REQUIRE(demote()->Failure());
            CHECK(runtime.LimitStructuralAdditionsAtSafePoint(2).Value() == 0);
            CHECK(capability.ResolveAgent(identity).Value() == canonical.Value());
            CHECK(population->EvaluatePromotions({0, 0, 0}, nearby).Value() == 0);
            allowDemotion = true;
            // A pose callback cannot redirect demotion to an equally revised replacement manifest.
            {
                auto other = AiReducedPopulation::Create({1, 1, 5000}, manifest);
                REQUIRE(other.HasValue());
                replacementPopulation.emplace(std::move(other).Value());
                auto transition = replacementPopulation->PrepareTransition(std::span{&identity, 1}, {});
                REQUIRE(transition.HasValue());
                REQUIRE(transition.Value().Publish().HasValue());
                REQUIRE(demote()->Failure());
                CHECK(capability.ResolveAgent(identity).Value() == canonical.Value());
                CHECK(population->EvaluatePromotions({0, 0, 0}, nearby).Value() == 0);
                CHECK(replacementPopulation->EvaluatePromotions({0, 0, 0}, nearby).Value() == 0);
                std::swap(*population, *replacementPopulation);
                replacementPopulation.reset();
            }
            REQUIRE(demote()->ResultValue());
            CHECK(runtime.LimitStructuralAdditionsAtSafePoint(2).Value() == 1);
            CHECK(capability.ResolveAgent(identity).HasError());
            CHECK(population->EvaluatePromotions({0, 0, 0}, nearby).Value() == 1);
            CHECK(nearby.front().agent == identity);
            CHECK(nearby.front().positionMillimeters[0] == 2000);

            REQUIRE(promote()->ResultValue());
            const auto replacement = capability.ResolveAgent(identity);
            REQUIRE(replacement.HasValue());
            CHECK(replacement.Value() != canonical.Value());
            CHECK(runtime.LimitStructuralAdditionsAtSafePoint(2).Value() == 0);
            CHECK(population->EvaluatePromotions({0, 0, 0}, nearby).Value() == 0);
            scenes.Shutdown();
        }

        TEST_CASE("Scene structural retirement rejects a foreign Scene with equal entity identities", "[ai][scene][structural]") {
            using namespace Runtime;
            const auto fixture = TestSupport::MakeFixture(10, 20, 30, 0);
            const std::array descriptors{fixture.descriptor};
            constexpr SceneObjectId object{1};
            SceneDefinitionBuilder builder{{30}, {1}};
            builder.Add({.object = object, .components = {.aiAgent = fixture.agent.agent, .aiController = fixture.agent.controller}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());

            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            RuntimeSceneService owner{fixture.binding.scene};
            RuntimeSceneService foreign{fixture.binding.scene};
            REQUIRE(owner.AddActivationParticipant(std::make_unique<AiSceneActivationParticipant>(runtime, descriptors)).HasValue());
            REQUIRE(owner.AddStructuralParticipant(runtime.MakeStructuralParticipant(descriptors)).HasValue());
            REQUIRE(foreign.AddStructuralParticipant(runtime.MakeStructuralParticipant(descriptors)).HasValue());
            const CancellationToken cancellation;
            const auto advance = [&](RuntimeSceneService &scenes, const std::uint64_t frame) {
                REQUIRE(scenes.OnPhase(RuntimePhase::CommitDeferredLifecycleChanges, {.frameNumber = frame, .cancellation = cancellation})
                            .HasValue());
            };
            for (auto *scenes : {&owner, &foreign}) {
                REQUIRE(scenes->Startup(cancellation).HasValue());
                REQUIRE(scenes->QueuePreparation(definition.Value()).HasValue());
                advance(*scenes, 1);
                REQUIRE(scenes->ActiveScene());
            }
            const auto ownerScene = *owner.ActiveScene();
            const auto foreignScene = *foreign.ActiveScene();
            REQUIRE_FALSE(ownerScene.SameIncarnation(foreignScene));
            const auto ownedEntity = ownerScene.Find(object);
            REQUIRE(ownedEntity);
            REQUIRE(foreignScene.Find(object) == ownedEntity);
            const auto capability = runtime.CapabilityAtSafePoint();
            const auto agent = capability.ResolveAgent(fixture.agent.agent.agent);
            REQUIRE(agent.HasValue());

            const auto retire = [&](RuntimeSceneService &scenes) {
                SceneCommandBuffer commands;
                commands.Destroy(*ownedEntity);
                const auto queued = scenes.QueueTrackedStructuralCommands(std::move(commands));
                REQUIRE(queued.HasValue());
                advance(scenes, 2);
                REQUIRE(queued.Value()->Complete());
                return queued.Value();
            };
            const auto rejected = retire(foreign);
            CHECK(rejected->ResultValue() == nullptr);
            if (const auto *failure = rejected->Failure())
                CHECK(failure->code.Value() == AIErrors::SceneActivationInvalid.code.Value());
            else
                FAIL_CHECK("Foreign Scene retirement must preserve both Scenes and their AI population.");
            CHECK(foreignScene.IsCurrent());
            CHECK(ownerScene.IsCurrent());
            const auto preserved = capability.ResolveAgent(fixture.agent.agent.agent);
            CHECK(preserved.HasValue());
            if (preserved.HasValue())
                CHECK(preserved.Value() == agent.Value());

            CHECK(retire(owner)->ResultValue());
            CHECK_FALSE(owner.ActiveScene()->Find(object));
            CHECK(foreign.ActiveScene()->Find(object) == ownedEntity);
            CHECK(capability.ResolveAgent(fixture.agent.agent.agent).HasError());
        }
    }  // namespace
}  // namespace Horo::AI
