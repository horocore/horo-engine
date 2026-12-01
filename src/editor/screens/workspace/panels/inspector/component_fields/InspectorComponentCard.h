#pragma once

/** @file InspectorComponentCard.h @brief Shared Inspector card controls and feedback. */

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

#include <array>
#include <span>
#include <string>

namespace Horo::Editor::InspectorPanelDetail {
    /** @brief Inspector-owned meaning attached to the generic card-title action surface. */
    struct ComponentTitleBarResult {
        bool resetRequested{false};
        bool toggleEnabledRequested{false};
        bool removeRequested{false};
    };

    /** @brief Component capabilities projected onto generic card actions for one frame. */
    struct ComponentTitleBarOptions {
        bool enabled{true};
        bool canReset{true};
        bool canToggleEnabled{true};
        bool canRemove{true};
    };

    /** @brief Reports Escape only when the Inspector card child window owns focus. */
    [[nodiscard]] inline bool IsInspectorCardEscapeRequested() noexcept {
        return ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    }

    /** @brief Localized labels consumed while composing one component title bar. */
    struct ComponentTitleBarLabels {
        const char *reset;
        const char *enable;
        const char *disable;
        const char *settings;
        const char *remove;
    };

    /** @brief Resolves the localized component-action labels for the current frame. */
    [[nodiscard]] inline ComponentTitleBarLabels ResolveComponentTitleBarLabels(const EditorGuiContext &context) {
        return {
            .reset = context.localization.Get("editor", "workspace.inspector.component.reset").c_str(),
            .enable = context.localization.Get("editor", "workspace.inspector.component.enable").c_str(),
            .disable = context.localization.Get("editor", "workspace.inspector.component.disable").c_str(),
            .settings = context.localization.Get("editor", "workspace.inspector.component.settings").c_str(),
            .remove = context.localization.Get("editor", "workspace.inspector.remove_component").c_str(),
        };
    }

    /** @brief Populates the enabled component actions exposed through the settings menu. */
    [[nodiscard]] inline std::size_t PopulateComponentMenuItems(const ComponentTitleBarOptions options,
                                                                const ComponentTitleBarLabels &labels, ComponentTitleBarResult &result,
                                                                std::array<Ui::CardMenuAction, 3> &items) {
        std::size_t count = 0;
        if (options.canReset)
            items[count++] = {.id = "reset", .label = labels.reset, .icon = Ui::UiIcon::Reset, .onInvoke = [&result] {
                result.resetRequested = true;
            }};
        if (options.canToggleEnabled)
            items[count++] = {.id = "toggle_enabled",
                              .label = options.enabled ? labels.disable : labels.enable,
                              .icon = options.enabled ? Ui::UiIcon::Check : Ui::UiIcon::CheckboxUnchecked,
                              .onInvoke = [&result] {
                result.toggleEnabledRequested = true;
            }};
        if (options.canRemove)
            items[count++] = {.id = "remove",
                              .label = labels.remove,
                              .icon = Ui::UiIcon::Delete,
                              .destructive = true,
                              .separatorBefore = count > 0,
                              .onInvoke = [&result] {
                result.removeRequested = true;
            }};
        return count;
    }

    /** @brief Binds Inspector semantics and localized copy to a generic card title bar. */
    [[nodiscard]] inline ComponentTitleBarResult DrawComponentTitleBar(Ui::Card &card, const char *title,
                                                                       const ComponentTitleBarOptions options,
                                                                       const EditorGuiContext &context) {
        ComponentTitleBarResult result;
        const ComponentTitleBarLabels labels = ResolveComponentTitleBarLabels(context);
        std::array<Ui::CardMenuAction, 3> menuItems;
        const std::size_t menuItemCount = PopulateComponentMenuItems(options, labels, result, menuItems);
        const std::span<const Ui::CardMenuAction> menu{menuItems.data(), menuItemCount};
        const std::array actions{
            Ui::CardTitleBarAction{
                .id = "reset",
                .icon = Ui::UiIcon::Reset,
                .title = labels.reset,
                .enabled = options.canReset,
                .onInvoke =
                    [&result] {
            result.resetRequested = true;
        },
            },
            Ui::CardTitleBarAction{
                .id = "enabled",
                .icon = options.enabled ? Ui::UiIcon::Check : Ui::UiIcon::CheckboxUnchecked,
                .title = options.enabled ? labels.disable : labels.enable,
                .enabled = options.canToggleEnabled,
                .active = options.enabled,
                .onInvoke =
                    [&result] {
            result.toggleEnabledRequested = true;
        },
            },
            Ui::CardTitleBarAction{
                .id = "settings",
                .icon = Ui::UiIcon::Settings,
                .title = labels.settings,
                .enabled = !menu.empty(),
                .menuItems = menu,
            },
        };
        card.DrawTitleBar({.id = "title_bar", .title = title, .fonts = context.theme.fonts, .actions = actions});
        return result;
    }

    /** @brief Draws one localized Inspector validation message with consistent spacing. */
    inline void DrawValidationMessageIfInvalid(const bool valid, const std::string &message, const Theme::Fonts &fonts,
                                               const float topSpacing, const float bottomSpacing = 0.0F) {
        if (valid)
            return;
        ImGui::SetCursorPosX(14.0F);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + topSpacing);
        Ui::ErrorText(message.c_str(), fonts);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + bottomSpacing);
    }
}  // namespace Horo::Editor::InspectorPanelDetail
