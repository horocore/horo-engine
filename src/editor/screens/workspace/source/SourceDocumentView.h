#pragma once

/** @file SourceDocumentView.h @brief Embedded source toolbar, language results and editor presentation. */

#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "Horo/Editor/SourceEditingCommand.h"
#include "Horo/Editor/SourceEditingPublication.h"
#include "Horo/Editor/SourceEditingTypes.h"
#include "Horo/Editor/SourceSaveRequest.h"
#include "Horo/Foundation/Result.h"
#include "SourceCodeActionIntent.h"
#include "SourceLanguageIntents.h"
#include "editor/source_editor/SourceSyntax.h"

#include <memory>
#include <optional>
#include <span>
#include <variant>

namespace Horo::Editor {
    struct EditorGuiContext;
    class SourceEditorSession;
    struct SourceLanguageHover;
    struct SourceLanguageStatus;
    struct SourceWorkspacePresentation;
    struct WorkspaceDocumentTab;

    namespace Language {
        struct LanguageResult;
        struct LanguageSourceFocus;
    }  // namespace Language

    /** @brief Active source's language presentation, borrowed for the synchronous draw. */
    struct SourceDocumentLanguageFrame final {
        const std::shared_ptr<const SourceLanguageCompletions> &completions;
        const std::shared_ptr<const SourceLanguageReferences> &references;
        const std::shared_ptr<const SourceLanguageSymbols> &symbols;
        const std::shared_ptr<const SourceLanguageCodeActions> &codeActions;
        const SourceCodeActionIntent *codeActionPreview{};
        const SourceLanguageHover *hover{};
        const SourceLanguageStatus *status{};
        SourceLanguage family{};
        bool scriptModuleBound{};
        bool configured{};
        bool unavailable{};
    };

    /** @brief Read-only active document and selection publications for one frame. */
    struct SourceDocumentViewFrame final {
        const SourceDocumentSnapshot &source;
        const std::optional<Result<SourceEditingPublication>> &editingResult;
        const std::shared_ptr<const Language::LanguageSourceFocus> &focus;
        std::shared_ptr<const Language::LanguageResult> diagnostics;
        SourceDocumentLanguageFrame language;
        DocumentInstanceId instance;
        SourceHistoryState history;
        bool dirty{};
        bool appliedReview{};
    };

    /** @brief At most one typed action emitted by the source surface. */
    using SourceDocumentViewAction =
        std::variant<std::monostate, SourceSaveRequest, SourceEditingCommand, SourceLanguageIntent, SourceCompletionIntent,
                     SourceReferenceIntent, SourceSymbolIntent, SourceCodeActionIntent>;

    /** @brief A selected action and the input capture of the presented editor and tools. */
    struct SourceDocumentViewOutput final {
        SourceDocumentViewAction action;
        std::optional<bool> textInputOwned; /**< Empty when no editor surface was presented. */
    };

    /** @brief Draws an admitted source publication using the view state owned by the session.
     * @param session Transient widget and tool state for the current project.
     * @param frame Current source, editing and language publications.
     * @param context Borrowed GUI settings, resources and localization.
     * @param workspaceCommandPending Whether the workspace has already emitted a command. Language requests require an empty slot.
     * @return The source action and current-frame input ownership, even when no edit occurs.
     */
    [[nodiscard]] SourceDocumentViewOutput DrawSourceDocumentView(SourceEditorSession &session, const SourceDocumentViewFrame &frame,
                                                                  const EditorGuiContext &context, bool workspaceCommandPending);

    /** @brief Retains open editor sessions and presents the focused source, if any.
     * @param session Transient widget and tool state for the current project.
     * @param tabs Current workspace tab order and exact identities.
     * @param active Current focused tab, if one owns the document area.
     * @param sourceWorkspace Current source leases, history and language publications in source tab order.
     * @param context Borrowed GUI settings, resources and localization.
     * @param workspaceCommandPending Whether the workspace has already emitted a command.
     * @return Typed output when a source tab owns the area, including its unavailable state, or an empty optional for another surface.
     */
    [[nodiscard]] std::optional<SourceDocumentViewOutput> DrawFocusedSourceDocument(
        SourceEditorSession &session, std::span<const WorkspaceDocumentTab> tabs, std::optional<DocumentInstanceId> active,
        const SourceWorkspacePresentation &sourceWorkspace, const EditorGuiContext &context, bool workspaceCommandPending);
}  // namespace Horo::Editor
