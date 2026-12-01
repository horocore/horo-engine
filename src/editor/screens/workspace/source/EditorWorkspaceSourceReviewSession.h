#pragma once

/** @file EditorWorkspaceSourceReviewSession.h @brief Owner-lane state for source review in one workspace. */

#include "../EditorWorkspaceController.h"
#include "Horo/Application/GameplayBuildContracts.h"
#include "Horo/Application/GameplayBuildRequest.h"
#include "Horo/Foundation/OperationId.h"
#include "editor/source_editor/SourceReviewApplication.h"

#include <memory>
#include <optional>

namespace Horo::Editor {
    /** @brief Keeps review authority and the validation of its exact saved application together. */
    struct EditorWorkspaceController::SourceReviewSession final {
        /** @brief One validation attempt tied to the saved review and its isolated native build. */
        struct ValidationRun final {
            std::shared_ptr<const SavedSourceReview> evidence;
            Application::GameplayBuildRequest request;
            std::optional<Application::GameplayBuildSessionId> build;
            std::optional<OperationId> test;
            Proposals::SourceReviewValidation refused{};
        };

        SourceReviewTransactions transactions;
        std::optional<ValidationRun> validation;
    };
}  // namespace Horo::Editor
