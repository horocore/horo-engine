#pragma once

/** @file DecisionGraphDocument.h @brief Immutable authored Decision document projection for Editor views. */

#include "Horo/AI/AIIdentity.h"
#include "Horo/AI/DecisionIdentity.h"
#include "Horo/Assets/AssetId.h"
#include "Horo/Assets/AssetSourceTypes.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"
#include "graph/DecisionGraphLayoutTypes.h"
#include "panels/DecisionStateMachineAuthoring.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Horo::AI {
    class DecisionAssetValidationReport;
    struct DecisionGraphSource;
}  // namespace Horo::AI

namespace Horo::Editor {
    struct DocumentRecoveryRecord;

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

    struct DecisionExternalReview final {
        Assets::AssetSourceIdentity source;
        Assets::AssetSourceIdentity layout;
        std::uint64_t revision{};
        bool graphChanged{};
        bool layoutChanged{};
        std::optional<Assets::AssetSourceIdentity> interruptedSave;
        bool operator==(const DecisionExternalReview &) const = default;
    };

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
