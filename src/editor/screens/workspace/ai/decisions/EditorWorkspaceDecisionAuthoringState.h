#pragma once

/** @file EditorWorkspaceDecisionAuthoringState.h @brief Owner-lane Decision draft state for one workspace. */

#include "DecisionGraphDocumentHistory.h"
#include "Horo/Assets/AssetSourceIdentity.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/Sha256.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "graph/DecisionGraphLayoutFwd.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>

namespace Horo::Editor {
    /** @brief Accepted disk identity and bounded authoring state for a single Decision session. */
    struct EditorWorkspaceController::DecisionGraphDraft final {
        std::weak_ptr<const AI::DecisionBlackboardProviderMetadata> reviewedSubtreeCatalog;
        Sha256Digest savedDigest;
        Sha256Digest currentDigest;
        std::size_t acceptedBytes{};
        Assets::AssetSourceIdentity acceptedLayout;
        std::shared_ptr<const AI::DecisionGraphSource> savedGraph;
        std::shared_ptr<const DecisionGraphLayout> savedLayout;
        DecisionGraphDocumentHistory history;
        std::uint64_t recoveryRevision{};
        bool recoveryAttempted{};
        std::shared_ptr<const DocumentRecoveryRecord> acceptedRecovery;
    };

    /** @brief Owns drafts through recovery and coordinated history publication on the workspace lane. */
    struct EditorWorkspaceController::DecisionAuthoringState final {
        using Drafts = std::map<DocumentInstanceId, DecisionGraphDraft>;

        Drafts drafts;
    };
}  // namespace Horo::Editor
