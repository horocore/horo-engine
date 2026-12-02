#pragma once

/** @file DecisionAuthoringEvidence.h @brief Detached selection and saved-subtree evidence carried by Decision views and edits. */

#include "Horo/AI/DecisionIdentityValues.h"
#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/Sha256.h"

#include <compare>
#include <cstdint>

namespace Horo::Editor {
    /** @brief Exact installed descriptor selected by the workspace Task picker. */
    struct DecisionTaskSelection final {
        AI::DecisionNodeTypeId type;
        AI::DecisionProviderId provider;
        std::uint32_t version{};
        std::uint64_t catalogRevision{};
        bool operator==(const DecisionTaskSelection &) const = default;
    };

    /** @brief Detached exact saved source evidence from the active tree's explicit target review. */
    struct BehaviorTreeSubtreeReview final {
        Assets::AssetId asset;
        AI::DecisionGraphAssetId graph;
        std::uint32_t graphVersion{};
        Sha256Digest digest;
        Sha256Digest schemaDigest;
        std::uint64_t registryRevision{};
        std::uint64_t catalogRevision{};
        std::uint64_t documentRevision{};
        auto operator<=>(const BehaviorTreeSubtreeReview &) const = default;
    };
}  // namespace Horo::Editor
