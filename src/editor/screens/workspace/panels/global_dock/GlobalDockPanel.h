#pragma once

#include "Horo/Editor/IGlobalDockPane.h"
#include "Horo/Editor/IWorkspacePanel.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Horo::Editor {
    class GlobalDockPanel final : public IWorkspacePanel {
    public:
        /** @brief Catalog scope shared by this surface and its view helpers. */
        static constexpr GuiLocalizationScope kTextScope{"workspace.global_dock"};

        /** @brief Creates an empty dock for explicit module composition.
         * @param initialPaneId Stable pane identity copied before registration. */
        explicit GlobalDockPanel(std::string_view initialPaneId);

        [[nodiscard]] std::string GetId() const override {
            return "horo.global_dock";
        }

        [[nodiscard]] std::string GetDisplayName() const override {
            return "workspace.panel.global_dock";
        }

        [[nodiscard]] WorkspaceDockArea GetDefaultDockArea() const override {
            return WorkspaceDockArea::Bottom;
        }

        [[nodiscard]] std::vector<std::string> GetObservedEventTypes() const override {
            return {};
        }

        void OnAttach(PanelContext &ctx) override;

        void OnDetach() override;

        void DrawIcon(ImDrawList *dl, const ImVec2 &pos, const ImVec2 &size, ImU32 color) override;

        void DrawPanel(const ImVec2 &pos, const ImVec2 &size, const EditorWorkspaceViewModel &vm, EditorWorkspaceViewCommandData &cmd,
                       const EditorGuiContext &ctx) override;

        /** @brief Returns the stable identity of the selected built-in or module-provided pane. */
        [[nodiscard]] std::string_view ActivePaneId() const noexcept {
            return activePaneId_;
        }

        /**
         * @brief Registers one pane before the panel is attached.
         * @param pane Owned pane implementation with a non-empty, unique identity.
         * @return True when the pane was accepted.
         */
        [[nodiscard]] bool RegisterPane(std::unique_ptr<IGlobalDockPane> pane);

        /** @brief Selects a registered pane by stable identity. */
        [[nodiscard]] bool ActivatePane(std::string_view paneId);
        /** @brief Borrows a registered pane for a composition-owned action.
         * @param paneId Stable pane identity. @return Matching pane or null. */
        [[nodiscard]] IGlobalDockPane *FindPane(std::string_view paneId);

    private:
        std::string activePaneId_;
        std::vector<std::unique_ptr<IGlobalDockPane>> panes_;
        bool attached_{false};
    };
}  // namespace Horo::Editor
