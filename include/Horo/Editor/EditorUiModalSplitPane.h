#pragma once

/** @file EditorUiModalSplitPane.h @brief Shared sidebar and content layout for Editor modals. */

#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/EditorUiModal.h"

#include <utility>

namespace Horo::Editor::Ui {
    /** @brief Presentation configuration for a modal sidebar/content split. */
    struct ModalSplitPaneProps {
        const char *id = "ModalSplitPane";
        ImVec2 size = {0.0F, 0.0F};
        float leadingWidth = Theme::Layout::SidebarW;
        float gap = 0.0F;
        ImVec2 leadingPadding = {Theme::Layout::SidebarPadX, Theme::Layout::SidebarPadY};
        ImVec2 contentPadding = {Theme::Layout::BodyPadX, Theme::Layout::BodyPadY};
        ImVec4 leadingBackground = Theme::Bg0();
        ImVec4 contentBackground = Theme::Bg1();
        bool drawDivider = true;
        bool leadingScrollable = false;
        bool contentScrollable = true;
    };

    /**
     * @brief Draws an optional-navigation modal layout without retaining callbacks.
     * @param props Split geometry and semantic surfaces.
     * @param drawLeading Draws sidebar/navigation content.
     * @param drawContent Draws the primary pane content.
     */
    template <typename LeadingFn, typename ContentFn>
    void ModalSplitPane(const ModalSplitPaneProps &props, LeadingFn &&drawLeading, ContentFn &&drawContent) {
        ImGui::PushID(props.id);
        ImVec2 leadingPosition;
        ImVec2 leadingSize;
        {
            const ScopedContentRegion leading({.id = "##leading",
                                               .size = {props.leadingWidth, props.size.y},
                                               .padding = props.leadingPadding,
                                               .background = props.leadingBackground,
                                               .scroll = props.leadingScrollable ? ContentRegionScroll::Automatic : ContentRegionScroll::Disabled});
            drawLeading();
            leadingPosition = ImGui::GetWindowPos();
            leadingSize = ImGui::GetWindowSize();
        }

        if (props.drawDivider) {
            ImGui::GetWindowDrawList()->AddLine({leadingPosition.x + leadingSize.x - 1.0F, leadingPosition.y},
                                                {leadingPosition.x + leadingSize.x - 1.0F, leadingPosition.y + leadingSize.y},
                                                Theme::U32(Theme::Border()), 1.0F);
        }

        ImGui::SameLine(0.0F, props.gap);
        {
            const ScopedContentRegion content({.id = "##content",
                                               .size = {0.0F, props.size.y},
                                               .padding = props.contentPadding,
                                               .background = props.contentBackground,
                                               .scroll = props.contentScrollable ? ContentRegionScroll::Automatic : ContentRegionScroll::Disabled});
            drawContent();
        }
        ImGui::PopID();
    }

    /**
     * @brief Draws the navigation and content inside the active modal's body.
     * @param modal Shell that reserves space for the title and footer.
     * @param props Split appearance and navigation width. The shell supplies the body height.
     * @param drawLeading Draws sidebar/navigation content.
     * @param drawContent Draws the primary pane content.
     */
    template <typename LeadingFn, typename ContentFn>
    void ModalBodySplitPane(const ScopedModalShell &modal, ModalSplitPaneProps props, LeadingFn &&drawLeading, ContentFn &&drawContent) {
        const float height = modal.BodyHeight();
        if (!modal.IsOpen() || height <= 0.0F)
            return;

        props.size.y = height;
        ModalSplitPane(props, std::forward<LeadingFn>(drawLeading), std::forward<ContentFn>(drawContent));
    }

}  // namespace Horo::Editor::Ui
