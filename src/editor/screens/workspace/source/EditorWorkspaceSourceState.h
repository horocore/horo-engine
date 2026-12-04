#pragma once

/** @file EditorWorkspaceSourceState.h @brief Owner-lane Source operations for one workspace. */

#include "../EditorWorkspaceController.h"
#include "Horo/Application/GameplayBuildContracts.h"
#include "Horo/Application/GameplayBuildRequest.h"
#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "Horo/Editor/SourceEditingTypes.h"
#include "Horo/Editor/SourceLanguageRequestKind.h"
#include "Horo/Editor/SourceSaveResult.h"
#include "Horo/Extensions/ScriptCapabilityContext.h"
#include "Horo/Foundation/OperationId.h"
#include "editor/language/ClangdProvider.h"
#include "editor/language/HoroScriptSyntax.h"
#include "editor/source_editor/SourceReviewApplication.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Horo::Editor {
    /** @brief Owns save outcomes, source review and language requests for the active workspace. */
    struct EditorWorkspaceController::SourceState final {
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

        std::optional<Result<SourceSaveResult>> saveOutcome;
        std::optional<Result<std::vector<SourceSaveAllItem>>> saveAllOutcome;
        std::optional<Result<bool>> closeOutcome;

        /** @brief Binds a language request and deadline to exact source and editing-view evidence. */
        struct PendingLanguage final {
            SourceDocumentSnapshot source;
            SourceLanguageRequestKind kind;
            SourceEditingView view;
            Language::ProjectLanguageRequest request;
            std::chrono::steady_clock::time_point deadline;
        };

        IExternalProcessRunner *languageRunner{};
        Language::ClangdSettings clangdSettings;
        std::unique_ptr<Language::ProjectLanguageWorkspace> language;
        std::shared_ptr<Extensions::ScriptModuleHostServices> scriptHost;
        Extensions::ScriptCapabilityScope scriptProject{Extensions::ScriptCapabilityScopeKind::Project};
        std::uint64_t scriptApiRevision{};
        Language::HoroScriptSyntaxWorkspace scriptSyntax;
        std::optional<PendingLanguage> pendingLanguage;
    };
}  // namespace Horo::Editor
