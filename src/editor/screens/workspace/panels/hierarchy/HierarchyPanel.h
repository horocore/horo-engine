#pragma once

/** @file HierarchyPanel.h @brief Adapts the Hierarchy view to the workspace panel host. */

#include "Horo/Editor/IWorkspacePanel.h"
#include "editor/screens/workspace/panels/hierarchy/HierarchyPanelView.h"

namespace Horo::Editor {
    /** @brief Workspace registration and frame adapter for the Hierarchy. */
    class HierarchyPanel final : public IWorkspacePanel {
    public:
        /** @brief Catalog scope for the workspace panel and its Hierarchy view. */
        static constexpr auto kTextScope = HierarchyPanelView::kTextScope;

        /** @brief Constructs the registered Hierarchy panel. */
        HierarchyPanel() : IWorkspacePanel(kTextScope) {}

        [[nodiscard]] std::string GetId() const override {
            return "horo.hierarchy";
        }

        [[nodiscard]] std::string GetDisplayName() const override {
            return "workspace.panel.hierarchy";
        }

        [[nodiscard]] WorkspaceDockArea GetDefaultDockArea() const override {
            return WorkspaceDockArea::Left;
        }

        [[nodiscard]] std::vector<std::string> GetObservedEventTypes() const override {
            return {"SceneDocumentChangedEvent", "SelectionChangedEvent"};
        }

        /** @copydoc IWorkspacePanel::OnAttach */
        void OnAttach(PanelContext &ctx) override;
        /** @copydoc IWorkspacePanel::OnDetach */
        void OnDetach() override;
        /** @brief Releases hidden rename/search focus.
         * @param command Current frame intent, preserved without publishing a rename.
         */
        void OnPresentationHidden(EditorWorkspaceViewCommandData &command) override;

        /** @copydoc IWorkspacePanel::DrawIcon */
        void DrawIcon(ImDrawList *dl, const ImVec2 &pos, const ImVec2 &size, ImU32 color) override;

        /** @copydoc IWorkspacePanel::DrawPanel */
        void DrawPanel(const ImVec2 &pos, const ImVec2 &size, const EditorWorkspaceViewModel &vm, EditorWorkspaceViewCommandData &cmd,
                       const EditorGuiContext &ctx) override;

    private:
        HierarchyPanelView view_;
    };
}  // namespace Horo::Editor
