#pragma once

/** @file DecisionGraphDocument.h @brief Immutable authored Decision document projection for Editor views. */

#include "DecisionAuthoringEvidence.h"
#include "DecisionExternalIntent.h"
#include "Horo/AI/DecisionPlanKind.h"
#include "Horo/Assets/AssetId.h"
#include "Horo/Assets/AssetSourceIdentity.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"
#include "graph/DecisionGraphLayoutFwd.h"
#include "panels/BehaviorTreeQueryReview.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace Horo::AI {
    class DecisionAssetValidationReport;
    struct DecisionGraphSource;
}  // namespace Horo::AI

namespace Horo::Editor {
    struct DocumentRecoveryRecord;

    /** @brief Immutable authored source projection independently of runtime graphs. */
    struct DecisionGraphWorkspaceDocument final {
        DocumentIdentity identity;
        Assets::AssetId asset;
        Sha256Digest source;
        std::shared_ptr<const AI::DecisionGraphSource> graph;
        std::uint64_t revision{};
        bool editable{};
        AI::DecisionPlanKind family{AI::DecisionPlanKind::StateMachine};
        std::shared_ptr<const DecisionGraphLayout> layout;
        bool layoutWritable{};
        std::optional<BehaviorTreeSubtreeReview> subtreeReview;
        std::optional<BehaviorTreeQueryReview> queryReview;
        bool dirty{};
        bool canUndo{};
        bool canRedo{};
        std::optional<Error> diagnostic;
        std::shared_ptr<const AI::DecisionAssetValidationReport> validation; /**< Typed targets from the last failed validation. */
        bool conflict{};
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
        std::optional<DecisionExternalReview> externalReview;
        std::optional<Assets::AssetSourceIdentity> interruptedSave;
    };
}  // namespace Horo::Editor
