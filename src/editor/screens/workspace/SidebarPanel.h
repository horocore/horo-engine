#pragma once

/** @file SidebarPanel.h @brief Shared workspace sidebar title and body preset. */

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/IWorkspacePanel.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

namespace Horo::Editor {
    /** @brief Fixed panel identity above a separately scrolling, theme-padded body. */
    struct SidebarPanel final {
        /** @brief Draws the activity icon and localized title, wrapping on narrow docks. */
        static void Header(IWorkspacePanel &panel, const EditorGuiContext &context) {
            const auto &tokens = Theme::GetActiveTokens();
            const auto &spacing = tokens.spacing;
            const float icon = Ui::ScaledLayoutValue(24.0F);
            const float gap = spacing.propertyRowGap;
            const float width = ImGui::GetContentRegionAvail().x;
            const float inset = std::min(spacing.sidebarPaddingX, width * 0.1F);
            const auto origin = ImGui::GetCursorScreenPos();
            const auto &title = context.localization.Get("editor", panel.GetDisplayName());
            const bool showIcon = width - 2 * inset > icon + gap + Theme::TextPx::Title() * 4;
            const float x = inset + (showIcon ? icon + gap : 0.0F);
            ImGui::SetCursorScreenPos({origin.x + x, origin.y + gap});
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(1.0F, width - x - inset));
            Ui::SectionTitle(title.c_str(), context.theme.fonts);
            ImGui::PopTextWrapPos();
            const float height = std::max(icon, ImGui::GetItemRectSize().y) + 2 * gap;
            if (showIcon)
                panel.DrawIcon(ImGui::GetWindowDrawList(), {origin.x + inset, origin.y + (height - icon) * 0.5F},
                               {icon, icon}, Theme::U32(Theme::Muted()));
            ImGui::SetCursorScreenPos({origin.x, origin.y + height});
            ImGui::Separator();
        }

        /** @brief Resolves the same body insets for titled and tabbed sidebars. */
        [[nodiscard]] static Ui::ContentRegionProps Body(const char *id, ImVec2 size) {
            const auto &spacing = Theme::GetActiveTokens().spacing;
            size.x = std::max(1.0F, size.x);
            size.y = std::max(1.0F, size.y);
            return {.id = id,
                    .size = size,
                    .padding = {std::min(spacing.sidebarPaddingX, size.x * 0.1F), std::min(spacing.sidebarPaddingY, size.y * 0.2F)}};
        }
    };
}  // namespace Horo::Editor
