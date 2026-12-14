#pragma once

#include "Horo/Editor/WorkspaceDocumentErrors.h"
#include "Horo/Editor/WorkspacePanelDropKind.h"
#include "Horo/Editor/WorkspacePanelPresentation.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Horo {
    class AtomicFileReplacementReceipt;
    class DurableFileSystem;
}  // namespace Horo

namespace Horo::Editor {
    /** @brief Policy applied when a persistent workspace document is closed. */
    enum class WorkspaceDocumentClosePolicy : std::uint8_t {
        RequireClean,
        DiscardChanges,
    };

    /** @brief Owns the editor workspace layout and applies validated panel mutations. */
    class WorkspacePanelHost {
    public:
        /** @brief Source-compatible name for the shared panel drop intent. */
        using DropKind = WorkspacePanelDropKind;

        /** @brief Starts a standalone host with its own presentation and document registry. */
        WorkspacePanelHost();

        /**
         * @brief Composes a host with workspace-owned presentation and document identity storage.
         * @param presentation Fresh workspace presentation updated by this host.
         * @param registry Session registry shared with document owners.
         * @pre Both arguments outlive the host. This host is the sole writer of the presentation.
         */
        WorkspacePanelHost(WorkspacePanelPresentation &presentation, DocumentIdentityRegistry &registry) noexcept;
        WorkspacePanelHost(const WorkspacePanelHost &) = delete;
        WorkspacePanelHost &operator=(const WorkspacePanelHost &) = delete;

        /**
         * @brief Attaches the workspace to a shared document identity registry.
         * @param registry Workspace/session registry used by source and asset open routes.
         * @pre No document tab may already be open in this host.
         * @post The registry is borrowed and must outlive this host.
         */
        void AttachDocumentIdentityRegistry(DocumentIdentityRegistry &registry) noexcept;

        [[nodiscard]] WorkspaceLayout &Layout() noexcept {
            return m_presentation.m_layout;
        }

        [[nodiscard]] const WorkspaceLayout &Layout() const noexcept {
            return m_presentation.Layout();
        }

        /** @brief Opens a panel in an existing tab stack and activates it. */
        [[nodiscard]] WorkspaceLayoutOperationResult OpenPanel(std::string_view panelId, std::string_view stackId);

        /** @brief Moves an existing panel tab to another stack and activates it. */
        [[nodiscard]] WorkspaceLayoutOperationResult MovePanel(std::string_view panelId, const TabPlacement &placement);

        /** @brief Closes a panel tab while preserving the stack active-tab invariant. */
        [[nodiscard]] WorkspaceLayoutOperationResult ClosePanel(std::string_view panelId);

        /** @brief Activates an existing tab in a stack. */
        [[nodiscard]] WorkspaceLayoutOperationResult SetActiveTab(std::string_view stackId, std::string_view panelId);

        /** @brief Docks a panel into a tab stack or creates a split around a target node. */
        [[nodiscard]] WorkspaceLayoutOperationResult DockPanel(std::string_view panelId, std::string_view targetNodeId, DropKind kind);

        /** @brief Opens or focuses one typed persistent document tab. */
        [[nodiscard]] Result<DocumentOpenResult> OpenDocument(const DocumentOpenKey &key);

        /**
         * @brief Closes one document tab after applying its dirty-state policy.
         * @param instance Session-local document instance to close.
         * @param policy Whether dirty content must be clean or may be discarded.
         * @return Success, or a typed dirty/unknown-instance error.
         */
        [[nodiscard]] Result<void> CloseDocument(DocumentInstanceId instance,
                                                 WorkspaceDocumentClosePolicy policy = WorkspaceDocumentClosePolicy::RequireClean);

        /** @brief Changes the dirty projection for one currently open document. */
        [[nodiscard]] Result<void> SetDocumentDirty(DocumentInstanceId instance, bool dirty);

        /** @brief Activates one currently open document without changing its source identity. */
        [[nodiscard]] Result<void> FocusDocument(DocumentInstanceId instance);

        /** @brief Moves an open document before another, or to the end, without changing focus or ownership.
         * @param instance Open document to move. @param before Existing destination, or empty for the end.
         * @return Success or unknown-instance error; rejected moves leave both live and persisted order unchanged. */
        [[nodiscard]] Result<void> MoveDocument(DocumentInstanceId instance, std::optional<DocumentInstanceId> before);

        /** @brief Reconciles tab identity and presence after the document owner retargets or closes a session.
         * @details Does not close, save, discard or reopen documents. Call after owner lifecycle operations on the workspace thread. */
        void RefreshDocuments();

        /** @brief Returns the current document tabs in workspace order. */
        [[nodiscard]] std::span<const WorkspaceDocumentTab> DocumentTabs() const noexcept {
            return m_presentation.DocumentTabs();
        }

        /** @brief Transfers focus to a workspace panel without closing or changing document tabs. */
        void ClearDocumentFocus() noexcept {
            m_presentation.m_activeDocument.reset();
        }

        /** @brief Returns the focused document instance, if a document currently owns presentation. */
        [[nodiscard]] std::optional<DocumentInstanceId> ActiveDocument() const noexcept {
            return m_presentation.ActiveDocument();
        }

        /** @brief Publishes through the host's composed filesystem; inspect the receipt on failure before claiming rollback.
         * @param files Borrowed durable owner. @param receipt Fresh tracked replacement result.
         * @param path Absolute destination. @param error Optional failure detail. @return Confirmed durable success.
         */
        [[nodiscard]] bool SaveLayout(DurableFileSystem &files, AtomicFileReplacementReceipt &receipt, const std::filesystem::path &path,
                                      std::string *error = nullptr) const;
        [[nodiscard]] bool RestoreLayout(const std::filesystem::path &path, std::string *error = nullptr);

    private:
        [[nodiscard]] bool CloseDocumentTabs(std::span<const WorkspaceDocumentTab> tabs, std::string *error);
        [[nodiscard]] std::vector<WorkspaceDocumentTab> ReopenDocumentTabs(std::span<const WorkspaceDocumentTab> tabs);
        void RestoreDocumentSnapshot(const WorkspaceLayout &layout, std::span<const WorkspaceDocumentTab> tabs,
                                     const std::optional<DocumentOpenKey> &activeKey);
        [[nodiscard]] Result<std::vector<WorkspaceDocumentTab>> OpenRestoredDocumentTabs(
            std::span<const SerializedDocumentOpenKey> documents, std::string *error);

        std::optional<WorkspacePanelPresentation> m_ownedPresentation;
        WorkspacePanelPresentation &m_presentation;
        DocumentIdentityRegistry m_ownedDocumentRegistry;
        DocumentIdentityRegistry *m_documentRegistry_{&m_ownedDocumentRegistry};
    };
}  // namespace Horo::Editor
