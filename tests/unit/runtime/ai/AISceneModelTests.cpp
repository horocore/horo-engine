#include "AiTestSupport.h"
#include "Horo/AI/AIErrors.h"
#include "Horo/AI/AISceneModel.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

namespace Horo::AI {
    namespace {
        using TestSupport::ExpectError;
        using TestSupport::MakeIdentity;

        TEST_CASE("AI scene components validate typed lifecycle bindings without resolving descriptors", "[unit][ai][scene]") {
            const AiAgentComponent agent{.agent = MakeIdentity<AgentId>(1),
                                         .schemaVersion = CurrentAiSceneComponentSchemaVersion,
                                         .startupPolicy = AiStartupPolicy::OnSceneActivation,
                                         .enabled = true};
            const AiControllerComponent controller{.controller = MakeIdentity<ControllerTypeId>(2),
                                                   .decisionAsset = MakeIdentity<DecisionGraphAssetId>(3),
                                                   .blackboardSchema = MakeIdentity<BlackboardSchemaId>(4),
                                                   .decisionKind = DecisionPlanKind::BehaviorTree,
                                                   .requiredCapabilities = AiCapabilitySet::Of(AiCapability::Behavior),
                                                   .schemaVersion = CurrentAiSceneComponentSchemaVersion,
                                                   .startupPolicy = AiStartupPolicy::OnSceneActivation,
                                                   .enabled = true};

            CHECK(ValidateAiAgentComponent(agent).HasValue());
            CHECK(ValidateAiControllerComponent(controller).HasValue());
            CHECK(ValidateAiSceneComponents(std::array{AiSceneComponentView{.agent = &agent, .controller = &controller}}).HasValue());

            const auto missingDescriptor =
                ValidateAiSceneComponents(std::array{AiSceneComponentView{.agent = nullptr, .controller = &controller}});
            CHECK(missingDescriptor.HasValue());

            AiControllerComponent invalid = controller;
            invalid.requiredCapabilities.bits |= 1U << 31U;
            ExpectError(ValidateAiControllerComponent(invalid), AIErrors::SceneComponentInvalid);

            invalid = controller;
            invalid.startupPolicy = static_cast<AiStartupPolicy>(255);
            ExpectError(ValidateAiControllerComponent(invalid), AIErrors::SceneComponentInvalid);
        }

        TEST_CASE("AI scene validation rejects duplicate authored identities", "[unit][ai][scene]") {
            const AiAgentComponent first{.agent = MakeIdentity<AgentId>(8)};
            const AiAgentComponent duplicate{.agent = first.agent};
            const auto duplicateResult =
                ValidateAiSceneComponents(std::array{AiSceneComponentView{.agent = &first, .controller = nullptr},
                                                     AiSceneComponentView{.agent = &duplicate, .controller = nullptr}});
            ExpectError(duplicateResult, AIErrors::DescriptorConflict);
        }
    }  // namespace
}  // namespace Horo::AI
