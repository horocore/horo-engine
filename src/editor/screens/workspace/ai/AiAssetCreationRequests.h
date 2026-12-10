#pragma once

/** @file AiAssetCreationRequests.h @brief Detached authoring requests for the first AI asset revision. */

#include "Horo/AI/BlackboardSchema.h"
#include "Horo/AI/DecisionControl.h"
#include "Horo/AI/DecisionIdentityValues.h"
#include "Horo/AI/DecisionPlanKind.h"
#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/Sha256.h"
#include "decisions/DecisionAuthoringEvidence.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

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

    /** @brief Exact saved assets and installed Task selected for an initial Tree query review. */
    struct InitialTreeQueryReviewRequest final {
        Assets::AssetId schema;
        Assets::AssetId query;
        DecisionTaskSelection task;
        bool operator==(const InitialTreeQueryReviewRequest &) const = default;
    };

    /** @brief Exact source digests admitted by a successful explicit review. */
    struct InitialTreeQuerySources final {
        Sha256Digest query;
        Sha256Digest schema;
    };

    /** @brief Sources and writable keys admitted by a successful explicit review. */
    struct InitialTreeQueryReview final {
        InitialTreeQueryReviewRequest request;
        InitialTreeQuerySources sources;
        std::vector<std::pair<AI::BlackboardKeyId, std::string>> keys;
    };

    /** @brief Query output requested for the initial Task, with exact saved-source evidence. */
    struct InitialTreeQueryOutput final {
        Assets::AssetId query;
        AI::BlackboardKeyId key;
        std::uint32_t timeoutTicks{};
        std::optional<InitialTreeQuerySources> reviewedSources;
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
        std::optional<InitialTreeQueryOutput> queryOutput;
    };

    /** @brief Confirmed first Blackboard asset and an explicitly authored initial key. */
    struct BlackboardCreationRequest final {
        std::string directory;
        std::string name;
        std::string keyName;
        AI::BlackboardKeyDescriptor key;
    };
}  // namespace Horo::Editor
