#pragma once

#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/SettingsModal.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace Horo::Editor::Ui {
    enum class BadgeTone : std::uint8_t;
}

namespace Horo::Editor::SettingsModalInternal {
    /** @brief Draws explicit local listening controls backed by the optional editor host. */
    void DrawMicrophoneMonitor(SettingsAudioTab &audio, const EditorGuiContext &context);

    namespace Layout {
        constexpr float ModalW = 960.0F;
        constexpr float ModalH = 680.0F;
        constexpr float ViewportPad = 48.0F;
        constexpr float HeaderH = 48.0F;
        constexpr float FooterH = Theme::Layout::FooterH;
        constexpr float NavW = 200.0F;
        constexpr float Radius = 4.0F;
    }  // namespace Layout

    enum class SettingsTab : int {
        General = 0,
        Appearance,
        Input,
        Rendering,
        Audio,
        Network,
        Navigation,
        Packages,
        Updates,
        Diagnostics,
        Plugins,
        Collision,
        ExtensionPages,
        CodeEditorAppearance,
        Keymaps,
        Prefab,
        Configuration,
        ProjectConfiguration,
        Accessibility,
    };

    struct NavItem {
        const char *label;
        const char *icon;
        SettingsTab tab;
    };

    struct PluginSpec {
        const char *name;
        const char *desc;
        const char *version;
        const char *statusLabel;
        Ui::BadgeTone statusTone;
        const char *category;
        int idx;
        bool *enabled;
    };

    struct PluginDetailHeaderSpec {
        const char *name;
        const char *desc;
        const char *scopeBadge;
        const char *signedBadge;
        Ui::BadgeTone signedTone;
        const char *restartBadge;
        const char *action1;
        const char *action2;
    };

    struct PermissionRowSpec {
        const char *icon;
        const char *title;
        const char *desc;
        const char *badgeText;
        Ui::BadgeTone badgeTone;
    };

    struct DiagnosticMetricSpec {
        const char *label;
        const char *value;
        const char *hint;
        ImVec4 valueColour;
    };

    [[nodiscard]] bool ContainsCaseInsensitive(const char *text, const std::string &query);

    /** @brief Draws a stable typed settings destination independently of its translated display label. */
    void DrawNavItem(SettingsState &st, const NavItem &item, const EditorGuiContext &ctx);
    void DrawNavigationContent(SettingsState &st, const EditorGuiContext &ctx);
    void DrawNavigationSettings(SettingsState &state, const EditorGuiContext &context);
    /** @brief Draw the cached project-owned prefab policy through typed commands and shared controls. */
    void DrawPrefabSettings(SettingsState &state, const EditorGuiContext &context);
    void DrawContent(SettingsState &st, const EditorGuiContext &ctx);
    /** @brief Reports whether the host contributed gameplay accessibility settings to the user draft. */
    [[nodiscard]] bool HasGameplayAccessibilitySettings(const SettingsState &state);
    /** @brief Renders descriptor fields for the active configuration or accessibility tab using the shared draft. */
    void DrawConfiguration(SettingsState &state, const EditorGuiContext &context, std::string_view titleKey);
    void DrawCollision(SettingsState &st, const EditorGuiContext &ctx);
    void DrawUpdates(SettingsState &st, const EditorGuiContext &ctx);
    [[nodiscard]] bool DrawFooterContent(SettingsState &st, EditorSettingsService &settings, const EditorGuiContext &ctx);

    void DrawPlugins(SettingsState &st, const EditorGuiContext &ctx);
    void DrawPluginSectionTabs(SettingsState &st, const EditorGuiContext &ctx);
    void DrawActiveTabIndicator();
    void DrawPluginList(SettingsState &st, const EditorGuiContext &ctx, float listW);
    void DrawPluginDetailPanel(SettingsState &st, const EditorGuiContext &ctx, float w, bool embedded = false);
    void DrawExtensionManager(SettingsState &st, const EditorGuiContext &ctx);

    void DrawPermissionRows(std::span<const PermissionRowSpec> rows, const EditorGuiContext &ctx);
    void DrawDiagnosticMetrics(std::span<const DiagnosticMetricSpec> metrics, const EditorGuiContext &ctx);
    void DrawDiagnosticActivity(std::span<const char *const> items, const EditorGuiContext &ctx);
    void DrawManifestBlock(const char *path, const char *manifest, const EditorGuiContext &ctx);
}  // namespace Horo::Editor::SettingsModalInternal
