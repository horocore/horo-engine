#pragma once

/** @file BlackboardDocumentIntent.h @brief Blackboard document requests with their exact displayed evidence. */

#include "Horo/Editor/BlackboardSchemaEdit.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace Horo::Application {
    struct BlackboardUsageReview;
}  // namespace Horo::Application

namespace Horo::Editor {
    struct DocumentRecoveryRecord;

    /** @brief Commands emitted by Blackboard presentation for an exact document revision. */
    enum class BlackboardDocumentOperation : std::uint8_t {
        Edit,
        Undo,
        Redo,
        Save,
        Reload,
        ReloadDiscardingDraft,
        MergeExternal,
        KeepLocal,
        RestoreRecovery,
        DiscardRecovery,
        ReviewUsages,
        ApplyReviewedEdit
    };

    /** @brief A document intent carrying the revision and any concrete review or recovery evidence shown to the user. */
    struct BlackboardWorkspaceRequest final {
        BlackboardDocumentFence fence;
        BlackboardDocumentOperation operation{BlackboardDocumentOperation::Edit};
        std::optional<BlackboardSchemaEdit> edit;
        std::optional<AI::BlackboardKeyId> reviewKey;
        std::optional<AI::BlackboardKeyId> replacement;
        std::shared_ptr<const Application::BlackboardUsageReview> expectedReview;
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
    };
}  // namespace Horo::Editor
