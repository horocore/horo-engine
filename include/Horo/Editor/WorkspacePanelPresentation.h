#pragma once

/** @file WorkspacePanelPresentation.h @brief Read-only layout, ordered tabs and focus for workspace presenters. */

#include "Horo/Editor/WorkspaceDocumentTab.h"
#include "Horo/Editor/WorkspaceLayout.h"

#include <optional>
#include <span>
#include <vector>

namespace Horo::Editor {
    class WorkspacePanelHost;

    /** @brief Copyable workspace presentation updated in place by its panel host. */
    class WorkspacePanelPresentation final {
    public:
        /** @brief Starts with the standard workspace dock tree and no open documents. */
        WorkspacePanelPresentation();

        /** @brief Borrows the current dock layout. */
        [[nodiscard]] const WorkspaceLayout &Layout() const noexcept {
            return m_layout;
        }

        /** @brief Borrows ordered document tabs until the next host mutation. */
        [[nodiscard]] std::span<const WorkspaceDocumentTab> DocumentTabs() const noexcept {
            return m_documentTabs;
        }

        /** @brief Returns the focused document instance, or empty for panel focus. */
        [[nodiscard]] std::optional<DocumentInstanceId> ActiveDocument() const noexcept {
            return m_activeDocument;
        }

    private:
        friend class WorkspacePanelHost;

        WorkspaceLayout m_layout;
        std::vector<WorkspaceDocumentTab> m_documentTabs;
        std::optional<DocumentInstanceId> m_activeDocument;
    };
}  // namespace Horo::Editor
