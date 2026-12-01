#pragma once

#include "Horo/Editor/IWorkspacePanel.h"
#include "editor/screens/workspace/panels/world_composition/WorldCompositionView.h"

namespace Horo::Editor {
    /** @brief Routes a layer presentation intent into the workspace command boundary.
     * @param intent At most one captured outliner action.
     * @param command Host output, unchanged for an empty intent.
     */
    void RouteWorldLayerOutlinerIntent(WorldLayerIntent intent, EditorWorkspaceViewCommandData &command);

    /** @brief Persistent World Composition tab; owns only disposable filter/table/path presentation.
     * The controller owns documents and query publication. No workspace or selection authority is retained here.
     */
    class WorldCompositionTab final : public IWorkspacePanel {
    public:
        /** @brief Catalog scope shared by this surface and its view helpers. */
        static constexpr GuiLocalizationScope kTextScope = WorldCompositionView::kTextScope;

        /** @brief Creates a surface with its required localization scope. */
        WorldCompositionTab() : IWorkspacePanel(kTextScope) {}

        [[nodiscard]] std::string GetId() const override {
            return "horo.world_composition";
        }

        [[nodiscard]] std::string GetDisplayName() const override {
            return "workspace.panel.world_composition";
        }

        [[nodiscard]] WorkspaceDockArea GetDefaultDockArea() const override {
            return WorkspaceDockArea::Document;
        }

        [[nodiscard]] std::vector<std::string> GetObservedEventTypes() const override {
            return {};
        }

        void OnAttach(PanelContext &) override {}

        /** @brief Releases cached source leases and disposable presentation on panel teardown. */
        void OnDetach() override;
        void DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, ImU32 color) override;
        void DrawPanel(const ImVec2 &position, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                       EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) override;

    private:
        WorldCompositionView view_;
    };
}  // namespace Horo::Editor
