#pragma once

/** @file InspectorAction.h @brief Shared Inspector action layout. */

#include "Horo/Editor/EditorUiComponents.h"

namespace Horo::Editor::InspectorFields {
    /** @brief Draws a full-width action and shows its complete label when clipped. */
    [[nodiscard]] inline bool DrawAction(const char *label, const Theme::Fonts &fonts, const bool enabled, const bool primary = false) {
        const float available = ImGui::GetContentRegionAvail().x;
        const bool clicked = Ui::Button({.label = label,
                                         .variant = primary ? Ui::ButtonVariant::Primary : Ui::ButtonVariant::Secondary,
                                         .enabled = enabled,
                                         .font = fonts.sans,
                                         .style = {.width = Ui::StyleWidth::FillAvailable}});
        if (ImGui::CalcTextSize(label).x > available && (ImGui::IsItemHovered() || ImGui::IsItemFocused()))
            Ui::ShowTooltip(label, &fonts);
        return clicked;
    }
}  // namespace Horo::Editor::InspectorFields
