#pragma once
/** @file FoliagePaletteTab.h @brief Routes foliage palette presentation through the workspace panel contract. */
#include "Horo/Editor/IWorkspacePanel.h"

namespace Horo::Editor {
    /** @brief Presentation only; the controller owns active type/selection and the document owns every placement. */
    class FoliagePaletteTab final : public IWorkspacePanel {
    public:
        /** @brief Binds the palette's localization scope to the workspace panel. */
        FoliagePaletteTab();

        [[nodiscard]] std::string GetId() const override {
            return "horo.foliage_palette";
        }

        [[nodiscard]] std::string GetDisplayName() const override {
            return "workspace.panel.foliage_palette";
        }

        [[nodiscard]] WorkspaceDockArea GetDefaultDockArea() const override {
            return WorkspaceDockArea::Right;
        }

        [[nodiscard]] std::vector<std::string> GetObservedEventTypes() const override {
            return {};
        }

        void OnAttach(PanelContext &) override {
            // Presentation reads the controller-owned model; attachment acquires no resources.
        }

        void OnDetach() override {
            // The controller retains selection and assets across panel attachment changes.
        }

        /** @brief Draws the palette icon. @param draw Activity bar draw list. @param position Icon origin.
         * @param size Icon bounds. @param color Resolved activity state color. */
        void DrawIcon(ImDrawList *draw, const ImVec2 &position, const ImVec2 &size, ImU32 color) override;
        /** @brief Draws the current palette and routes actions against the displayed document.
         * @param position Panel origin. @param size Panel bounds. @param model Current workspace publication.
         * @param command Receives the typed workspace action, if any. @param context Borrowed GUI services. */
        void DrawPanel(const ImVec2 &position, const ImVec2 &size, const EditorWorkspaceViewModel &model,
                       EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) override;
    };
}  // namespace Horo::Editor
