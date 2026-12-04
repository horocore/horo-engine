#pragma once

/** @file EditorWorkspaceBlackboardState.h @brief Owner-lane Blackboard documents and edit coordination. */

#include "editor/screens/workspace/ai/blackboard/BlackboardUsageReviewSession.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace Horo::Application {
    struct BlackboardUsageReview;
}

namespace Horo::AI {
    class DecisionNodeGeneration;
}

namespace Horo::Editor {
    class BlackboardSchemaDocument;
    struct DocumentRecoveryRecord;

    /** @brief Keeps Blackboard document, recovery and migration ownership on the workspace lane. */
    struct EditorWorkspaceBlackboardState final {
        /** @brief Starts empty document, recovery and migration state. */
        EditorWorkspaceBlackboardState();
        /** @brief Releases the owned documents after the workspace joins its workers. */
        ~EditorWorkspaceBlackboardState();

        /** @brief Exact checkpoint acknowledgement and transfer authority for one Blackboard tab. */
        struct Recovery final {
            std::uint64_t recoveryRevision{};
            bool recoveryAttempted{};
            std::shared_ptr<const DocumentRecoveryRecord> acceptedRecovery;
        };

        /** @brief Participants in a workspace-local history transition. */
        struct ReferenceGroup final {
            std::uint64_t identity{};
            DocumentInstanceId schema;
            std::vector<DocumentInstanceId> decisions;
            std::shared_ptr<const Application::BlackboardUsageReview> review;
            std::shared_ptr<const AI::DecisionNodeGeneration> nodes;
            bool applied{true};
            bool saving{};
        };

        std::vector<std::unique_ptr<BlackboardSchemaDocument>> documents;
        std::map<DocumentInstanceId, Recovery> recovery;
        BlackboardUsageReviewSession usageReview;
        std::map<DocumentInstanceId, std::shared_ptr<const AI::DecisionNodeGeneration>> reviewGenerations;
        std::optional<ReferenceGroup> referenceGroup;
        std::uint64_t nextReferenceGroup{1};
    };
}  // namespace Horo::Editor
