#pragma once

/** @file AiAssetCreationRequests.h @brief Detached authoring requests for the first AI asset revision. */

#include "Horo/AI/BlackboardSchema.h"
#include "Horo/AI/DecisionControl.h"
#include "Horo/AI/DecisionIdentityValues.h"
#include "Horo/AI/DecisionPlanKind.h"
#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/Sha256.h"

#include <cstdint>
#include <optional>
#include <string>

namespace Horo::Editor {
    /** @brief Confirmed initial State Machine with an explicit saved schema and terminal outcome. */
    struct StateMachineCreationRequest final {
        std::string directory;
        std::string name;
        Assets::AssetId schema;
        AI::DecisionStateTerminal outcome{AI::DecisionStateTerminal::Succeeded};
    };

    /** @brief Explicit first Utility score input from a saved scalar key. */
    struct InitialUtilityScore final {
        AI::BlackboardKeyId key;
        Sha256Digest schemaSource; /**< Exact saved schema shown when the key was offered. */
        double minimum{};
        double maximum{1};
    };

    /** @brief Confirmed first Behavior Tree or Utility with an exact native task and registry revision. */
    struct TaskDecisionCreationRequest final {
        std::string directory;
        std::string name;
        Assets::AssetId schema;
        AI::DecisionPlanKind family{AI::DecisionPlanKind::BehaviorTree};
        AI::DecisionNodeTypeId task;
        AI::DecisionProviderId provider;
        std::uint32_t version{};
        std::uint64_t catalogRevision{};
        std::optional<InitialUtilityScore> score;
    };

    /** @brief Confirmed first Blackboard asset and an explicitly authored initial key. */
    struct BlackboardCreationRequest final {
        std::string directory;
        std::string name;
        std::string keyName;
        AI::BlackboardKeyDescriptor key;
    };
}  // namespace Horo::Editor
