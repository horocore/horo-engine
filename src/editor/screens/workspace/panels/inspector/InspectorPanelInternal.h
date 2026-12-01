#pragma once

/**
 * @file InspectorPanelInternal.h
 * @brief Private shared drawing helpers for Inspector panel translation units.
 */

#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/panels/inspector/InspectorPanel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <memory>
#include <utility>
#include <variant>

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

    struct BehaviorFieldVisitor {
        Gameplay::BehaviorField &field;
        const std::span<const char *const, 2> enabledEntries;
        const EditorGuiContext &context;

        bool operator()(bool &fieldVal) const {
            if (int selected = fieldVal ? 1 : 0;
                Ui::DrawComboPropRow(field.name.c_str(), "value", selected, enabledEntries, context.theme.fonts)) {
                fieldVal = selected != 0;
                return true;
            }
            return false;
        }

        bool operator()(double &fieldVal) const {
            auto draft = static_cast<float>(fieldVal);
            if (const auto [changed, committed] = Ui::DrawFloatPropRow(field.name.c_str(), "value", draft, context.theme.fonts);
                committed) {
                fieldVal = static_cast<double>(draft);
                return true;
            }
            return false;
        }

        bool operator()(std::int64_t &fieldVal) const {
            auto draft = static_cast<float>(fieldVal);
            const auto [changed, committed] =
                Ui::DrawFloatPropRow(field.name.c_str(), "value", draft, context.theme.fonts, Ui::FloatPropertyOptions{.speed = 1.0F});
            if (committed) {
                fieldVal = static_cast<std::int64_t>(draft);
                return true;
            }
            return false;
        }

        bool operator()(Math::Vec3 &fieldVal) const {
            std::array draft{fieldVal.x, fieldVal.y, fieldVal.z};
            if (const auto edit = Ui::DrawFloat3PropRow(field.name.c_str(), "value", draft, context.theme.fonts); edit.committed) {
                fieldVal = {draft[0], draft[1], draft[2]};
                return true;
            }
            return false;
        }

        bool operator()(const std::string &fieldVal) const {
            Ui::DrawPropRow(field.name.c_str(), fieldVal.c_str(), context.theme.fonts);
            return false;
        }

        template <typename T> bool operator()([[maybe_unused]] const T &) const noexcept {
            return false;
        }
    };

    /** @brief Renders a single dynamic behavior field using typed std::visit dispatch. */
    bool DrawBehaviorField(Gameplay::BehaviorField &field, const std::span<const char *const, 2> enabledEntries,
                           const EditorGuiContext &context);

    /** @brief Result of drawing one attached behavior card. */
    struct BehaviorCardResult {
        Gameplay::BehaviorComponent edited;
        bool committed{false};
        bool removeRequested{false};
    };

    /** @brief Draws one behavior card and reports the requested mutation. */
    [[nodiscard]] inline BehaviorCardResult DrawBehaviorCard(const Gameplay::BehaviorComponent &attached,
                                                             const Gameplay::BehaviorDescriptor *descriptor,
                                                             const std::span<const char *const, 2> enabledEntries,
                                                             const EditorGuiContext &context,
                                                             const std::span<const std::string> customFields = {}) {
        const bool missing = descriptor == nullptr;
        const std::string sectionText =
            missing ? context.localization.Get("editor", "workspace.inspector.behavior_missing") + " — " + attached.typeId.Value()
                    : descriptor->displayName;
        BehaviorCardResult result{.edited = attached};
        Ui::Card card(Ui::CardProps{.id = "##BehaviorCard"});
        const ComponentTitleBarResult header =
            DrawComponentTitleBar(card, sectionText.c_str(),
                                  {.enabled = result.edited.enabled, .canReset = false, .canToggleEnabled = true, .canRemove = true},
                                  context);
        result.removeRequested = header.removeRequested;
        if (header.toggleEnabledRequested) {
            result.edited.enabled = !result.edited.enabled;
            result.committed = true;
        }
        if (!card.BeginBody())
            return result;

        ImGui::BeginDisabled(!result.edited.enabled);
        if (int enabled = result.edited.enabled ? 1 : 0;
            Ui::DrawComboPropRow(context.localization.Get("editor", "workspace.inspector.behavior_enabled").c_str(), "enabled", enabled,
                                 enabledEntries, context.theme.fonts)) {
            result.edited.enabled = enabled != 0;
            result.committed = true;
        }
        if (!missing) {
            for (Gameplay::BehaviorField &field : result.edited.fields)
                if (std::ranges::find(customFields, field.name) == customFields.end())
                    result.committed |= DrawBehaviorField(field, enabledEntries, context);
        }
        ImGui::EndDisabled();
        return result;
    }

    /** @brief Geometry shared by the editable object title and its trailing controls. */
    struct ObjectTitleLayout {
        float uiScale;
        float rowHeight;
        float optionsWidth;
        float trailingWidth;
    };

    /** @brief Resolves object-title geometry from the active UI scale. */
    [[nodiscard]] inline ObjectTitleLayout ResolveObjectTitleLayout() {
        const float uiScale = Theme::GetActiveTokens().sizes.uiScale;
        const float optionsWidth = 30.0F * uiScale;
        return {.uiScale = uiScale,
                .rowHeight = 38.0F * uiScale,
                .optionsWidth = optionsWidth,
                .trailingWidth = optionsWidth + 6.0F * uiScale};
    }

    /** @brief Adopts a component-removal command when no earlier Inspector command won the frame. */
    [[nodiscard]] bool TryAdoptComponentRemoval(bool removeRequested, const SceneObject &object,
                                                EditorWorkspaceViewCommandData &command, ComponentType type);

}  // namespace Horo::Editor::InspectorPanelDetail
