#pragma once

/** @file InputMappingPanel.h @brief Workspace adapter for the mounted Input Mapping presentation. */

#include "Horo/Editor/IWorkspacePanel.h"
#include "InputMappingIdentity.h"
#include "InputMappingPresentation.h"

namespace Horo::Editor {
    /** @brief Connects Input Mapping to the current workspace project and modal route. */
    class InputMappingPanel final : public IWorkspacePanel {
    public:
        InputMappingPanel() : IWorkspacePanel(kInputMappingTextScope) {}

        [[nodiscard]] std::string GetId() const override {
            return std::string{kInputMappingPanelId};
        }

        [[nodiscard]] std::string GetDisplayName() const override {
            return "workspace.input_mapping.title";
        }

        [[nodiscard]] WorkspaceDockArea GetDefaultDockArea() const override {
            return WorkspaceDockArea::Right;
        }

        [[nodiscard]] std::vector<std::string> GetObservedEventTypes() const override {
            return {};
        }

        void OnAttach(PanelContext &context) override;
        void OnDetach() override;
        void OnPresentationHidden(EditorWorkspaceViewCommandData &command) override;
        void DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, ImU32 color) override;
        void DrawPanel(const ImVec2 &position, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                       EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) override;

    private:
        Input::InputRouter *input_{nullptr}; /**< Borrowed for the current panel mount. */
        InputMappingPresentation presentation_;
        std::filesystem::path projectRoot_; /**< Copied from the project mounted with this panel. */
    };
}  // namespace Horo::Editor
