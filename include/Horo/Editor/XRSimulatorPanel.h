#pragma once
/** @file XRSimulatorPanel.h @brief Localized explicit synthetic control surface for the existing canonical Play owner. */
#include "Horo/Editor/IWorkspacePanel.h"

#include <memory>
#include <string>
#include <vector>

namespace Horo::Editor {
    class XRSimulatorPanelView;

    /** @brief Routes synthetic simulator Play requests through the workspace. */
    class XRSimulatorPanel final : public IWorkspacePanel {
    public:
        static constexpr GuiLocalizationScope kTextScope{"workspace.xr_simulator"};

        /** @brief Creates a workspace panel with its own view state. */
        XRSimulatorPanel();
        /** @brief Copies the existing UI state and attached capabilities. @param other Panel to copy on the UI lane. */
        XRSimulatorPanel(const XRSimulatorPanel &other);
        /** @brief Releases the independently owned view. */
        ~XRSimulatorPanel() override;

        [[nodiscard]] std::string GetId() const override {
            return "horo.xr_simulator";
        }

        [[nodiscard]] std::string GetDisplayName() const override {
            return "workspace.xr_simulator.title";
        }

        [[nodiscard]] WorkspaceDockArea GetDefaultDockArea() const override {
            return WorkspaceDockArea::Right;
        }

        [[nodiscard]] std::vector<std::string> GetObservedEventTypes() const override {
            return {};
        }

        void OnAttach(PanelContext &context) override;
        void OnDetach() override;
        void DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, ImU32 color) override;
        void DrawPanel(const ImVec2 &position, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                       EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) override;

    private:
        std::unique_ptr<XRSimulatorPanelView> view_;
    };
}  // namespace Horo::Editor
