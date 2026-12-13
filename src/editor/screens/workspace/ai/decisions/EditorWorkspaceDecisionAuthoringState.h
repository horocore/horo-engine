#pragma once

/** @file EditorWorkspaceDecisionAuthoringState.h @brief Owner-lane Decision draft state for one workspace. */

#include "DecisionGraphDocumentHistory.h"
#include "DecisionWorkspaceNavigation.h"
#include "Horo/Assets/AssetSourceIdentity.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/Sha256.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "graph/DecisionGraphLayoutFwd.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <variant>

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

    /** @brief Owns graph authoring and source navigation state on the workspace lane. */
    struct EditorWorkspaceController::DecisionAuthoringState final {
        using Drafts = std::map<DocumentInstanceId, DecisionGraphDraft>;

        /** @brief Detached graph or entity location associated with one published Build Output row. */
        struct PlayDiagnosticTarget final {
            std::uint64_t sequence;
            std::variant<PlayDecisionGraphNavigationRequest, PlayDecisionNavigationRequest> request;
        };

        Drafts drafts;
        std::deque<PlayDiagnosticTarget> playDiagnosticTargets; /**< Sorted by store sequence and bounded by its retention. */
    };
}  // namespace Horo::Editor
