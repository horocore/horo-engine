#pragma once

/** @file WorkspaceAiHistoryTarget.h @brief Shared history ownership for focused AI authoring documents. */

#include "editor/input/WorkspaceHistoryShortcut.h"

#include <variant>

namespace Horo::Editor {
    struct BlackboardWorkspaceDocument;
    struct DecisionGraphWorkspaceDocument;
    struct EditorWorkspaceViewCommandData;
    struct EditorWorkspaceViewModel;
    struct EnvironmentQueryWorkspaceDocument;

    /** @brief Borrows the active AI document through one menu or keyboard dispatch. */
    class WorkspaceAiHistoryTarget final {
    public:
        /** @brief Resolves the focused AI document from the current workspace publication.
         * @param view Workspace presentation that must outlive the dispatch.
         */
        explicit WorkspaceAiHistoryTarget(const EditorWorkspaceViewModel &view);

        /** @brief Reports whether an AI tab owns the interaction, including unavailable or read-only tabs. */
        [[nodiscard]] bool OwnsHistory() const noexcept;

        /** @brief Reports whether the focused tab can issue history commands. */
        [[nodiscard]] bool CanRequestHistory() const noexcept;

        /** @brief Builds the approved document's command with its exact revision.
         * @param action History operation selected by the menu or keyboard.
         * @return Fenced command, or an empty command when the document cannot accept the operation.
         */
        [[nodiscard]] EditorWorkspaceViewCommandData MakeCommand(WorkspaceHistoryShortcut action) const;

    private:
        struct ReadOnly {};

        std::variant<std::monostate, ReadOnly, const BlackboardWorkspaceDocument *, const EnvironmentQueryWorkspaceDocument *,
                     const DecisionGraphWorkspaceDocument *>
            document_;
    };
}  // namespace Horo::Editor
