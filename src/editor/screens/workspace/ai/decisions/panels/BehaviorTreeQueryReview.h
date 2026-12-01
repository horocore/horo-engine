#pragma once

/** @file BehaviorTreeQueryReview.h @brief Saved query evidence projected by Decision authoring. */

#include "../DecisionAuthoringEvidence.h"
#include "Horo/AI/AIIdentity.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Horo::Editor {
    /** @brief Saved inputs and compatible writable keys for the reviewed task and revision. */
    struct BehaviorTreeQueryReview final {
        Assets::AssetId asset;
        AI::DecisionNodeId node;
        std::uint64_t documentRevision{};
        Sha256Digest queryDigest;
        Sha256Digest schemaDigest;
        AI::QueryId query;
        AI::QueryResultSchemaId result;
        std::uint32_t resultVersion{};
        AI::QueryItemTypeId item;
        std::vector<std::pair<AI::BlackboardKeyId, std::string>> keys;
        std::optional<DecisionTaskSelection> task;
    };
}  // namespace Horo::Editor
