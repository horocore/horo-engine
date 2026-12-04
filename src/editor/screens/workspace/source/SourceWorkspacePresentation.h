#pragma once

/** @file SourceWorkspacePresentation.h @brief Detached source document, editing and language publications for a workspace. */

#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "Horo/Editor/SourceEditingPublication.h"
#include "Horo/Editor/SourceEditingTypes.h"
#include "Horo/Foundation/Result.h"
#include "SourceCodeActionIntent.h"
#include "SourceLanguageStatus.h"
#include "editor/language/ScriptModuleSourceBinding.h"

#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace Horo::Editor::Language {
    struct LanguageResult;
    struct LanguageSourceFocus;
}  // namespace Horo::Editor::Language

namespace Horo::Editor {
    struct SourceLanguageCodeActions;
    struct SourceLanguageCompletions;
    struct SourceLanguageReferences;
    struct SourceLanguageSymbols;

    /** @brief Value-owned presentation of source tabs and their exact immutable publications. */
    struct SourceWorkspacePresentation final {
        std::vector<SourceDocumentSnapshot> documents; /**< Retained leases in source tab order, including empty slots. */
        SourceDocumentSnapshot appliedReview;          /**< Exact active buffer from the latest live source review receipt. */
        std::map<DocumentInstanceId, std::shared_ptr<const Language::LanguageResult>> diagnostics;
        std::shared_ptr<const Language::LanguageSourceFocus> focus;
        std::shared_ptr<const SourceLanguageCompletions> completions;
        std::shared_ptr<const SourceLanguageReferences> references;
        std::shared_ptr<const SourceLanguageSymbols> symbols;
        std::shared_ptr<const SourceLanguageCodeActions> codeActions;
        std::optional<SourceCodeActionIntent> codeActionPreview;
        std::vector<Language::ScriptModuleSourceBinding> scriptBindings;
        std::optional<SourceLanguageHover> hover;
        std::optional<SourceLanguageStatus> status;
        bool languageConfigured{};
        bool languageUnavailable{};              /**< Native source editing remains available. */
        std::vector<SourceHistoryState> history; /**< In the same order as the published snapshots. */
        std::optional<Result<SourceEditingPublication>> editingResult;
    };
}  // namespace Horo::Editor
