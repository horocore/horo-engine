#include "../extension_pages/EditorPageView.h"
#include "Horo/Editor/EditorMicrophoneControls.h"
#include "Horo/Editor/EditorSettingsStore.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/SettingsModal.h"
#include "Horo/Extensions/EditorActivityHost.h"
#include "Horo/Extensions/ExtensionInventory.h"
#include "Horo/Extensions/ExtensionMarketplace.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Network/NetworkPreviewPreferences.h"
#include "SettingsModalInternal.h"
#include "editor/input/EditorInputActions.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <imgui.h>
#include <memory>
#include <ranges>
#include <span>
#include <vector>

namespace Horo::Editor::SettingsModalInternal {
    using namespace Theme;
    using namespace Ui;
    using Theme::ScopedTextStyle;

    void DrawNavGroup(const char *label, const EditorGuiContext &ctx) {
        ImGui::Dummy({0.0F, 5.0F});
        ScopedTextStyle ts(ctx.theme.fonts.sansEmphasis, TextPx::Label(), FontPx::SansEmphasis);
        ImGui::PushStyleColor(ImGuiCol_Text, Dim());
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 10.0F);
        ImGui::TextUnformatted(label);
        ImGui::PopStyleColor();
    }

    /** @copydoc DrawNavItem */
    void DrawNavItem(SettingsState &st, const NavItem &item, const EditorGuiContext &ctx) {
        const bool active = st.activeTab == static_cast<int>(item.tab);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float rowW = ImGui::GetContentRegionAvail().x;
        constexpr float rowH = 32.0F;

        ImGui::PushID(static_cast<int>(item.tab));
        ImGui::InvisibleButton("nav", {rowW, rowH});
        if (ImGui::IsItemClicked()) {
            if (st.activeTab != static_cast<int>(item.tab)) {
                LOG_DEBUG("editor.settings", "Settings tab changed to '%s'.", item.label);
            }
            st.activeTab = static_cast<int>(item.tab);
        }
        const bool hovered = ImGui::IsItemHovered();

        auto *dl = ImGui::GetWindowDrawList();
        if (active || hovered) {
            const auto accentGlow = ImVec4{Accent().x, Accent().y, Accent().z, 0.14F};
            dl->AddRectFilled(pos, {pos.x + rowW, pos.y + rowH}, U32(active ? accentGlow : Hover()), Layout::Radius);
        }
        if (active) {
            dl->AddRectFilled(pos, {pos.x + 2.0F, pos.y + rowH}, U32(Accent()), 1.0F);
        }

        ImGui::SetCursorScreenPos({pos.x + 12.0F, pos.y + (rowH - TextPx::Label()) * 0.5F});
        {
            ScopedTextStyle ts(ctx.theme.fonts.sansEmphasis, TextPx::Label(), FontPx::SansEmphasis);
            ImGui::PushStyleColor(ImGuiCol_Text, active ? Accent() : Muted());
            ImGui::TextUnformatted(item.icon);
            ImGui::PopStyleColor();
        }
        ImGui::SameLine(0.0F, 10.0F);
        {
            ScopedTextStyle ts(ctx.theme.fonts.sans, TextPx::Body(), FontPx::Sans);
            ImGui::PushStyleColor(ImGuiCol_Text, active ? Text() : Muted());
            ImGui::TextUnformatted(item.label);
            ImGui::PopStyleColor();
        }
        ImGui::SetCursorScreenPos({pos.x, pos.y + rowH + 1.0F});
        ImGui::PopID();
    }

    void DrawNavigationContent(SettingsState &st, const EditorGuiContext &ctx) {
        using enum SettingsTab;
        const std::string editor = SettingsModal::kTextScope.Text(ctx.localization, "nav.editor");
        const std::string general = SettingsModal::kTextScope.Text(ctx.localization, "nav.general");
        const std::string appearance = SettingsModal::kTextScope.Text(ctx.localization, "nav.appearance");
        const std::string input = SettingsModal::kTextScope.Text(ctx.localization, "nav.input");
        const std::string engine = SettingsModal::kTextScope.Text(ctx.localization, "nav.engine");
        const std::string rendering = SettingsModal::kTextScope.Text(ctx.localization, "nav.rendering");
        const std::string audio = SettingsModal::kTextScope.Text(ctx.localization, "nav.audio");
        const std::string network = SettingsModal::kTextScope.Text(ctx.localization, "nav.network");
        const std::string packages = SettingsModal::kTextScope.Text(ctx.localization, "nav.packages");
        const std::string updates = SettingsModal::kTextScope.Text(ctx.localization, "nav.updates");
        const std::string tools = SettingsModal::kTextScope.Text(ctx.localization, "nav.tools");
        const std::string diagnostics = SettingsModal::kTextScope.Text(ctx.localization, "nav.diagnostics");
        const std::string plugins = SettingsModal::kTextScope.Text(ctx.localization, "nav.plugins");
        DrawNavGroup(editor.c_str(), ctx);
        DrawNavItem(st, {general.c_str(), "G", General}, ctx);
        DrawNavItem(st, {appearance.c_str(), "A", Appearance}, ctx);
        DrawNavItem(st, {input.c_str(), "I", Input}, ctx);
        if (HasGameplayAccessibilitySettings(st))
            DrawNavItem(st, {SettingsModal::kTextScope.Text(ctx.localization, "accessibility.title").c_str(), "A", Accessibility}, ctx);
        const auto &codeEditor = SettingsModal::kTextScope.Text(ctx.localization, "nav.code_editor");
        const auto &keymaps = SettingsModal::kTextScope.Text(ctx.localization, "nav.keymaps");
        DrawNavGroup(codeEditor.c_str(), ctx);
        DrawNavItem(st, {appearance.c_str(), "A", CodeEditorAppearance}, ctx);
        DrawNavItem(st, {keymaps.c_str(), "K", Keymaps}, ctx);
        DrawNavGroup(engine.c_str(), ctx);
        DrawNavItem(st, {rendering.c_str(), "R", Rendering}, ctx);
        DrawNavItem(st, {SettingsModal::kTextScope.Text(ctx.localization, "collision.title").c_str(), "C", Collision}, ctx);
        DrawNavItem(st, {audio.c_str(), "S", Audio}, ctx);
        DrawNavItem(st, {network.c_str(), "N", Network}, ctx);
        const auto &navigation = SettingsModal::kTextScope.Text(ctx.localization, "nav.navigation");
        DrawNavItem(st, {navigation.c_str(), "N", Navigation}, ctx);
        DrawNavItem(st, {SettingsModal::kTextScope.Text(ctx.localization, "prefab.title").c_str(), "P", Prefab}, ctx);
        DrawNavItem(st, {packages.c_str(), "K", Packages}, ctx);
        DrawNavItem(st, {updates.c_str(), "U", Updates}, ctx);
        DrawNavGroup(tools.c_str(), ctx);
        DrawNavItem(st, {SettingsModal::kTextScope.Text(ctx.localization, "configuration.title").c_str(), "C", Configuration}, ctx);
        if (st.projectConfiguration || st.projectConfigurationError)
            DrawNavItem(st,
                        {SettingsModal::kTextScope.Text(ctx.localization, "configuration.project_nav").c_str(), "P", ProjectConfiguration},
                        ctx);
        DrawNavItem(st, {diagnostics.c_str(), "D", Diagnostics}, ctx);
        DrawNavItem(st, {plugins.c_str(), "P", Plugins}, ctx);
        if (st.extensionPages) {
            const auto &pages = SettingsModal::kTextScope.Text(ctx.localization, "extension_pages.title");
            DrawNavItem(st, {pages.c_str(), "E", ExtensionPages}, ctx);
        }
    }

    void DrawGeneral(SettingsState &st, const EditorGuiContext &ctx) {
        const std::array<std::string, 3> startupStr = {SettingsModal::kTextScope.Text(ctx.localization, "general.startup_welcome"),
                                                       SettingsModal::kTextScope.Text(ctx.localization, "general.startup_last"),
                                                       SettingsModal::kTextScope.Text(ctx.localization, "general.startup_browser")};
        const std::array<const char *, 3> kStartup = {startupStr[0].c_str(), startupStr[1].c_str(), startupStr[2].c_str()};
        const std::string sectionTitle = SettingsModal::kTextScope.Text(ctx.localization, "nav.general");
        SectionTitle(sectionTitle.c_str(), ctx.theme.fonts);
        const std::string startupGroup = SettingsModal::kTextScope.Text(ctx.localization, "general.startup_group");
        SettingGroup(startupGroup.c_str(), ctx.theme.fonts, true);
        const std::string startupLabel = SettingsModal::kTextScope.Text(ctx.localization, "general.startup_behavior");
        const std::string startupDescription = SettingsModal::kTextScope.Text(ctx.localization, "general.startup_behavior.description");
        const std::string autosaveLabel = SettingsModal::kTextScope.Text(ctx.localization, "general.autosave_interval");
        const std::string autosaveDescription = SettingsModal::kTextScope.Text(ctx.localization, "general.autosave_interval.description");
        const std::string confirmLabel = SettingsModal::kTextScope.Text(ctx.localization, "general.confirm_exit");
        const std::string confirmDescription = SettingsModal::kTextScope.Text(ctx.localization, "general.confirm_exit.description");
        const std::string restoreLabel = SettingsModal::kTextScope.Text(ctx.localization, "general.restore_workspace");
        const std::string restoreDescription = SettingsModal::kTextScope.Text(ctx.localization, "general.restore_workspace.description");
        const std::string defaultSceneLabel = SettingsModal::kTextScope.Text(ctx.localization, "general.default_scene");
        const std::string defaultSceneDescription = SettingsModal::kTextScope.Text(ctx.localization, "general.default_scene.description");
        SettingRow(startupLabel.c_str(), startupDescription.c_str(), ctx.theme.fonts, [&st, &ctx, kStartup, &startupLabel]() {
            (void)ComboControl(startupLabel.c_str(), "##startup", &st.general.startupAction, kStartup.data(),
                               kStartup.size(), ctx.theme.fonts);
        });
        SettingRow(autosaveLabel.c_str(), autosaveDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &autosaveLabel]() {
            SliderIntControl(autosaveLabel.c_str(), "##autosave", &st.general.autoSaveInterval, 0, 30, SliderValueFormat::Minutes,
                             ctx.theme.fonts);
        });
        SettingRow(confirmLabel.c_str(), confirmDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &confirmLabel]() {
            (void)ToggleControl(confirmLabel.c_str(), "confirm-exit", &st.general.confirmExit, ctx.theme.fonts);
        });
        const std::string sessionGroup = SettingsModal::kTextScope.Text(ctx.localization, "general.session_group");
        SettingGroup(sessionGroup.c_str(), ctx.theme.fonts);
        SettingRow(restoreLabel.c_str(), restoreDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &restoreLabel]() {
            (void)ToggleControl(restoreLabel.c_str(), "restore-workspace", &st.general.restoreWorkspace, ctx.theme.fonts);
        });
        SettingRow(defaultSceneLabel.c_str(), defaultSceneDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &defaultSceneLabel]() {
            (void)InputTextControl(defaultSceneLabel.c_str(), "##default-scene", st.general.defaultScene, 64, ctx.theme.fonts);
        });
        const std::string english = SettingsModal::kTextScope.Text(ctx.localization, "language.english");
        const std::string turkish = SettingsModal::kTextScope.Text(ctx.localization, "language.turkish");
        const std::array<const char *, 2> kLanguages = {english.c_str(), turkish.c_str()};
        const std::string languageLabel = SettingsModal::kTextScope.Text(ctx.localization, "language");
        const std::string languageDescription = SettingsModal::kTextScope.Text(ctx.localization, "language.description");
        SettingRow(languageLabel.c_str(), languageDescription.c_str(), ctx.theme.fonts, [&st, &ctx, kLanguages, &languageLabel]() {
            int languageIndex = st.general.languageTag == "tr-TR" ? 1 : 0;
            if (ComboControl(languageLabel.c_str(), "##language", &languageIndex, kLanguages.data(), kLanguages.size(), ctx.theme.fonts)) {
                st.general.languageTag = languageIndex == 1 ? "tr-TR" : "en-US";
                st.dirty = true;
            }
        });
    }

    void DrawAppearance(SettingsState &st, const EditorGuiContext &ctx) {
        const std::string sectionTitle = SettingsModal::kTextScope.Text(ctx.localization, "nav.appearance");
        SectionTitle(sectionTitle.c_str(), ctx.theme.fonts);
        const std::string themeGroup = SettingsModal::kTextScope.Text(ctx.localization, "appearance.theme_group");
        SettingGroup(themeGroup.c_str(), ctx.theme.fonts, true);
        const std::string colorThemeLabel = SettingsModal::kTextScope.Text(ctx.localization, "appearance.color_theme");
        const std::string colorThemeDescription = SettingsModal::kTextScope.Text(ctx.localization, "appearance.color_theme.description");
        const std::string customThemeLabel = SettingsModal::kTextScope.Text(ctx.localization, "appearance.custom_theme");
        const std::string customThemeDescription = SettingsModal::kTextScope.Text(ctx.localization, "appearance.custom_theme.description");
        const std::string accentLabel = SettingsModal::kTextScope.Text(ctx.localization, "appearance.accent_color");
        const std::string accentDescription = SettingsModal::kTextScope.Text(ctx.localization, "appearance.accent_color.description");
        SettingRow(colorThemeLabel.c_str(), colorThemeDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &colorThemeLabel]() {
            const auto &themeList = GetThemeList();
            static std::vector<const char *> s_names;
            s_names.clear();
            for (const auto &t : themeList)
                s_names.push_back(t.name.c_str());

            const auto count = static_cast<int>(s_names.size());
            if (st.appearance.themeIndex >= count)
                st.appearance.themeIndex = 0;

            const int prev = st.appearance.themeIndex;
            (void)ComboControl(colorThemeLabel.c_str(), "##theme", &st.appearance.themeIndex, s_names.data(), count, ctx.theme.fonts);
            if (st.appearance.themeIndex != prev) {
                // Defer: apply at start of next frame to avoid mid-frame style glitches
                st.appearance.themeId = themeList[static_cast<std::size_t>(st.appearance.themeIndex)].id;
                st.appearance.pendingThemeIndex = st.appearance.themeIndex;
                st.dirty = true;
            }
        });
        SettingRow(customThemeLabel.c_str(), customThemeDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &customThemeLabel]() {
            (void)InputTextControl(customThemeLabel.c_str(), "##custom-theme", st.appearance.customThemePath, 128, ctx.theme.fonts);
        });
        SettingRow(accentLabel.c_str(), accentDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &accentLabel]() {
            (void)ColorHexControl(accentLabel.c_str(), "accent-color", st.appearance.accentHex, 16, ctx.theme.fonts);
        });
    }

    /** @brief Presents source editor appearance using the same committed settings authority as the workspace. */
    void DrawCodeEditorAppearance(SettingsState &st, const EditorGuiContext &ctx) {
        const auto &title = SettingsModal::kTextScope.Text(ctx.localization, "nav.code_editor");
        SectionTitle(title.c_str(), ctx.theme.fonts);
        const auto &fontSizeLabel = SettingsModal::kTextScope.Text(ctx.localization, "appearance.code_font_size");
        const auto &fontSizeDescription = SettingsModal::kTextScope.Text(ctx.localization, "appearance.code_font_size.description");
        const std::string typoGroup = SettingsModal::kTextScope.Text(ctx.localization, "appearance.typography_group");
        SettingGroup(typoGroup.c_str(), ctx.theme.fonts, true);
        const auto &familyLabel = SettingsModal::kTextScope.Text(ctx.localization, "code_editor.font_family");
        const auto &familyDescription = SettingsModal::kTextScope.Text(ctx.localization, "code_editor.font_family.description");
        SettingRow(familyLabel.c_str(), familyDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &familyLabel] {
            const auto &families = ctx.theme.fonts.codeFamilies;
            int selected = 0;
            for (std::size_t index = 0; index < families.size(); ++index)
                if (families[index].name == st.appearance.codeFontFamily)
                    selected = static_cast<int>(index);
            const ComboItemSource source{.label = [&families](int index) {
                return families[static_cast<std::size_t>(index)].name.c_str();
            }};
            if (!families.empty() && ComboControl(familyLabel.c_str(), "##code-family", &selected,
                                                  static_cast<int>(families.size()), source, ctx.theme.fonts))
                st.appearance.codeFontFamily = families[static_cast<std::size_t>(selected)].name;
        });
        SettingRow(fontSizeLabel.c_str(), fontSizeDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &fontSizeLabel]() {
            (void)InputTextControl(fontSizeLabel.c_str(), "##font-size", st.appearance.editorFontSize, 8, ctx.theme.fonts);
        });
        const auto &behavior = SettingsModal::kTextScope.Text(ctx.localization, "code_editor.behavior");
        SettingGroup(behavior.c_str(), ctx.theme.fonts);
        for (const auto &entry : CodeEditorBooleanSettings()) {
            const std::string key = std::string{"code_editor."} + entry.key;
            const auto label = SettingsModal::kTextScope.Text(ctx.localization, key);
            const auto description = SettingsModal::kTextScope.Text(ctx.localization, key + ".description");
            SettingRow(label.c_str(), description.c_str(), ctx.theme.fonts, [&entry, &st, &ctx, &label] {
                static_cast<void>(ToggleControl(label.c_str(), entry.key, &(st.appearance.codeEditor.*entry.member), ctx.theme.fonts));
            });
        }
        for (const auto &entry : CodeEditorIntegerSettings()) {
            const std::string key = std::string{"code_editor."} + entry.key;
            const auto label = SettingsModal::kTextScope.Text(ctx.localization, key);
            const auto description = SettingsModal::kTextScope.Text(ctx.localization, key + ".description");
            SettingRow(label.c_str(), description.c_str(), ctx.theme.fonts, [&entry, &st, &ctx, &label] {
                SliderIntControl(label.c_str(), entry.key, &(st.appearance.codeEditor.*entry.member), entry.minimum, entry.maximum,
                                 SliderValueFormat::Integer, ctx.theme.fonts);
            });
        }
    }

    void DrawInput(SettingsState &st, const EditorGuiContext &ctx) {
        const std::string sectionTitle = SettingsModal::kTextScope.Text(ctx.localization, "nav.input");
        SectionTitle(sectionTitle.c_str(), ctx.theme.fonts);
        const std::string navGroup = SettingsModal::kTextScope.Text(ctx.localization, "input.navigation_group");
        SettingGroup(navGroup.c_str(), ctx.theme.fonts, true);
        const std::string orbitLabel = SettingsModal::kTextScope.Text(ctx.localization, "input.orbit_sensitivity");
        const std::string orbitDescription = SettingsModal::kTextScope.Text(ctx.localization, "input.orbit_sensitivity.description");
        const std::string panLabel = SettingsModal::kTextScope.Text(ctx.localization, "input.pan_sensitivity");
        const std::string panDescription = SettingsModal::kTextScope.Text(ctx.localization, "input.pan_sensitivity.description");
        const std::string invertLabel = SettingsModal::kTextScope.Text(ctx.localization, "input.invert_orbit_y");
        const std::string invertDescription = SettingsModal::kTextScope.Text(ctx.localization, "input.invert_orbit_y.description");
        SettingRow(orbitLabel.c_str(), orbitDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &orbitLabel]() {
            SliderIntControl(orbitLabel.c_str(), "##orbit", &st.input.orbitSensitivity, 10, 300, SliderValueFormat::Integer,
                             ctx.theme.fonts);
        });
        SettingRow(panLabel.c_str(), panDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &panLabel]() {
            SliderIntControl(panLabel.c_str(), "##pan", &st.input.panSensitivity, 10, 300, SliderValueFormat::Integer, ctx.theme.fonts);
        });
        SettingRow(invertLabel.c_str(), invertDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &invertLabel]() {
            (void)ToggleControl(invertLabel.c_str(), "invert-y", &st.input.invertOrbitY, ctx.theme.fonts);
        });
    }

    /** @brief Edits registered commands without creating a second shortcut store. */
    void DrawKeymaps(SettingsState &st, const EditorGuiContext &ctx) {
        const auto &title = SettingsModal::kTextScope.Text(ctx.localization, "nav.keymaps");
        SectionTitle(title.c_str(), ctx.theme.fonts);
        const std::string mappingsGroup = SettingsModal::kTextScope.Text(ctx.localization, "input.mappings_group");
        const std::string mappingsDescription = SettingsModal::kTextScope.Text(ctx.localization, "input.mappings_description");
        SettingGroup(mappingsGroup.c_str(), ctx.theme.fonts);
        Ui::Hint(mappingsDescription.c_str(), ctx.theme.fonts);
        auto &profile = st.input.keymap.profile;
        std::vector<Input::ActionDescriptor> contributions;
        if (st.extensionCommands)
            for (const auto &entry : st.extensionCommands->PreparedCommands()) {
                std::vector<Input::InputBinding> defaults;
                if (const auto binding = ParseEditorShortcut(entry.command.shortcut))
                    defaults.push_back(*binding);
                contributions.emplace_back(Input::ActionId{entry.command.id.value}, Input::ActionValueType::Digital,
                                           Input::InputContextId{kEditorWorkspaceInputContext}, false, std::move(defaults));
            }
        const auto actions = EditorKeymapActions(profile, contributions);
        for (const auto &action : actions) {
            if (action.valueType != Input::ActionValueType::Digital)
                continue;
            const auto &id = action.id.Value();
            ImGui::PushID(id.c_str());
            std::string label = id.starts_with("editor.") ? ctx.localization.Get("editor", "settings.keymap." + id) : id;
            if (st.extensionCommands)
                for (const auto &entry : st.extensionCommands->PreparedCommands())
                    if (entry.command.id.value == id)
                        label = st.extensionCommands->LocalizedText(entry.provider, entry.command.labelLocalizationKey,
                                                                    ctx.settings.settings.languageTag);
            auto bindings = std::span<const Input::InputBinding>{action.defaultBindings};
            for (const auto &entry : profile.overrides)
                if (entry.action == action.id)
                    bindings = entry.bindings;
            std::string chord;
            if (!bindings.empty()) {
                const auto preferred = std::ranges::find_if(bindings, [](const auto &binding) {
                    return ImGui::GetIO().ConfigMacOSXBehaviors ? binding.requiredModifiers.command : binding.requiredModifiers.control;
                });
                chord = Ui::ShortcutLabel(preferred != bindings.end() ? *preferred : bindings.front());
            }
            const bool listening = st.input.recordingAction == id;
            std::string button = chord;
            if (listening)
                button = SettingsModal::kTextScope.Text(ctx.localization, "keymap.recording");
            else if (button.empty())
                button = SettingsModal::kTextScope.Text(ctx.localization, "keymap.unassigned");
            SettingRow(label.c_str(), "", ctx.theme.fonts, [&button, &ctx, &st, &id, &profile, &action] {
                if (Ui::Button({.label = button.c_str(), .variant = Ui::ButtonVariant::Secondary, .font = ctx.theme.fonts.sans}))
                    st.input.recordingAction = id;
                ImGui::SameLine();
                if (Ui::Button({.label = SettingsModal::kTextScope.Text(ctx.localization, "keymap.reset").c_str(),
                                .variant = Ui::ButtonVariant::Secondary,
                                .font = ctx.theme.fonts.sans})) {
                    std::erase_if(profile.overrides, [&action](const auto &entry) {
                        return entry.action == action.id;
                    });
                    st.input.recordingAction.clear();
                }
            });
            if (listening) {
                Input::InputBinding captured;
                if (Ui::CaptureShortcut(captured)) {
                    if (captured.key != Input::Key::Escape) {
                        std::erase_if(profile.overrides, [&action](const auto &entry) {
                            return entry.action == action.id;
                        });
                        profile.overrides.push_back({action.id, {captured}});
                    }
                    st.input.recordingAction.clear();
                }
            }
            ImGui::PopID();
        }
        const auto report = Input::ValidateBindingProfile(actions, profile);
        if (!report.IsValid())
            Ui::ErrorText(SettingsModal::kTextScope.Text(ctx.localization, "keymap.conflict").c_str(), ctx.theme.fonts);
    }

    void DrawRendering(SettingsState &st, const EditorGuiContext &ctx) {
        const std::array<std::string, 4> viewportText = {SettingsModal::kTextScope.Text(ctx.localization, "rendering.shaded"),
                                                         SettingsModal::kTextScope.Text(ctx.localization, "rendering.wireframe"),
                                                         SettingsModal::kTextScope.Text(ctx.localization, "rendering.lit"),
                                                         SettingsModal::kTextScope.Text(ctx.localization, "rendering.unlit")};
        const std::array<const char *, 4> kViewport = {viewportText[0].c_str(), viewportText[1].c_str(), viewportText[2].c_str(),
                                                       viewportText[3].c_str()};
        const std::array<std::string, 4> tierText = {SettingsModal::kTextScope.Text(ctx.localization, "rendering.high_end"),
                                                     SettingsModal::kTextScope.Text(ctx.localization, "rendering.dx12_vulkan"),
                                                     SettingsModal::kTextScope.Text(ctx.localization, "rendering.dx11"),
                                                     SettingsModal::kTextScope.Text(ctx.localization, "rendering.es3")};
        const std::array<const char *, 4> kTier = {tierText[0].c_str(), tierText[1].c_str(), tierText[2].c_str(), tierText[3].c_str()};
        const std::string sectionTitle = SettingsModal::kTextScope.Text(ctx.localization, "nav.rendering");
        SectionTitle(sectionTitle.c_str(), ctx.theme.fonts);
        const std::string viewportGroup = SettingsModal::kTextScope.Text(ctx.localization, "rendering.viewport_group");
        SettingGroup(viewportGroup.c_str(), ctx.theme.fonts, true);
        const std::string viewportLabel = SettingsModal::kTextScope.Text(ctx.localization, "rendering.viewport_mode");
        const std::string viewportDescription = SettingsModal::kTextScope.Text(ctx.localization, "rendering.viewport_mode.description");
        const std::string gridLabel = SettingsModal::kTextScope.Text(ctx.localization, "rendering.grid_overlay");
        const std::string gridDescription = SettingsModal::kTextScope.Text(ctx.localization, "rendering.grid_overlay.description");
        const std::string tierLabel = SettingsModal::kTextScope.Text(ctx.localization, "rendering.tier");
        const std::string tierDescription = SettingsModal::kTextScope.Text(ctx.localization, "rendering.tier.description");
        const std::string budgetLabel = SettingsModal::kTextScope.Text(ctx.localization, "rendering.texture_budget");
        const std::string budgetDescription = SettingsModal::kTextScope.Text(ctx.localization, "rendering.texture_budget.description");
        SettingRow(viewportLabel.c_str(), viewportDescription.c_str(), ctx.theme.fonts, [&st, &ctx, kViewport, &viewportLabel]() {
            (void)ComboControl(viewportLabel.c_str(), "##viewport", &st.rendering.viewportMode, kViewport.data(),
                               kViewport.size(), ctx.theme.fonts);
        });
        SettingRow(gridLabel.c_str(), gridDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &gridLabel]() {
            (void)ToggleControl(gridLabel.c_str(), "grid", &st.rendering.gridOverlay, ctx.theme.fonts);
        });
        const std::string qualityGroup = SettingsModal::kTextScope.Text(ctx.localization, "rendering.quality_group");
        SettingGroup(qualityGroup.c_str(), ctx.theme.fonts);
        SettingRow(tierLabel.c_str(), tierDescription.c_str(), ctx.theme.fonts, [&st, &ctx, kTier, &tierLabel]() {
            (void)ComboControl(tierLabel.c_str(), "##tier", &st.rendering.renderingTier, kTier.data(), kTier.size(), ctx.theme.fonts);
        });
        SettingRow(budgetLabel.c_str(), budgetDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &budgetLabel]() {
            (void)InputTextControl(budgetLabel.c_str(), "##texture-budget", st.rendering.textureBudget, 32, ctx.theme.fonts);
        });
    }

    namespace {
        /** @brief Resolves exactly one label for the host-reported permission state. */
        const char *MicrophoneStatusKey(const EditorMicrophonePermissionStatus status) noexcept {
            using enum EditorMicrophonePermissionStatus;
            switch (status) {
                case Required:
                    return "audio.microphone.required";
                case Pending:
                    return "audio.microphone.pending";
                case Granted:
                    return "audio.microphone.granted";
                case Denied:
                    return "audio.microphone.denied";
                case Unavailable:
                    return "audio.microphone.unavailable";
            }
            return "audio.microphone.unavailable";
        }

        /** @brief Displays the optional permission control without opening an input stream. */
        void DrawMicrophonePermission(const EditorGuiContext &ctx) {
            auto *permission = ctx.microphonePermission;
            if (!permission)
                return;
            const auto status = permission->Status();
            const auto &title = SettingsModal::kTextScope.Text(ctx.localization, "audio.microphone.title");
            const auto &description = SettingsModal::kTextScope.Text(ctx.localization, MicrophoneStatusKey(status));
            const auto &action = SettingsModal::kTextScope.Text(ctx.localization, "audio.microphone.request");
            SettingRow(title.c_str(), description.c_str(), ctx.theme.fonts, [&ctx, permission, status, &action] {
                if (Ui::Button({.label = action.c_str(),
                                .variant = Ui::ButtonVariant::Secondary,
                                .enabled = status == EditorMicrophonePermissionStatus::Required,
                                .font = ctx.theme.fonts.sans}))
                    permission->Request();
            }, "microphone-permission", SettingRowLayout::Stacked);
        }

        /** @brief Selects an explicit endpoint using the existing keyboard-accessible combo. */
        void DrawMicrophoneInput(SettingsAudioTab &audio, const EditorGuiContext &ctx, const IEditorMicrophonePermission &microphone) {
            const auto inputs = microphone.Inputs();
            if (inputs.empty())
                return;
            const auto &label = SettingsModal::kTextScope.Text(ctx.localization, "audio.microphone.input");
            const ComboItemSource source{.label = [inputs](const int index) {
                return inputs[static_cast<std::size_t>(index)].c_str();
            }};
            SettingRow(label.c_str(), "", ctx.theme.fonts, [&audio, &ctx, inputs, &source, &label] {
                (void)ComboControl(label.c_str(), "##microphone-input", &audio.microphoneInput,
                                   static_cast<int>(inputs.size()), source, ctx.theme.fonts);
            }, "microphone-input", SettingRowLayout::Stacked);
        }

        /** @brief Keeps the chosen device explicit and disables start until selection resolves. */
        void DrawMicrophoneStart(SettingsAudioTab &audio, IEditorMicrophonePermission &microphone, const std::string &scan,
                                 const std::string &start) {
            if (Button({.label = scan.c_str(), .variant = ButtonVariant::Secondary})) {
                audio.microphoneInput = -1;
                microphone.ScanInputs();
            }
            const bool selected =
                audio.microphoneInput >= 0 && static_cast<std::size_t>(audio.microphoneInput) < microphone.Inputs().size();
            if (Button({.label = start.c_str(), .variant = ButtonVariant::Secondary, .enabled = selected}))
                microphone.StartTest(static_cast<std::size_t>(audio.microphoneInput));
        }

        /** @brief Returns the localized live indicator separate from OS permission. */
        const char *MicrophoneTestKey(const EditorMicrophoneTestStatus status) noexcept {
            using enum EditorMicrophoneTestStatus;
            switch (status) {
                case Starting:
                    return "audio.microphone.starting";
                case Capturing:
                    return "audio.microphone.capturing";
                case Failed:
                    return "audio.microphone.test_failed";
                case Idle:
                    return "audio.microphone.test_description";
            }
            return "audio.microphone.test_description";
        }

        /** @brief Displays the current level with a numeric value independently of the meter fill. */
        void DrawMicrophoneLevel(const EditorGuiContext &ctx, const float peak) {
            const auto &label = SettingsModal::kTextScope.Text(ctx.localization, "audio.microphone.input_level");
            const auto percent = static_cast<int>(std::clamp(peak, 0.0F, 1.0F) * 100.0F + 0.5F);
            const auto value = std::format("{} / 100", percent);
            SettingRow(label.c_str(), "", ctx.theme.fonts, [peak, &value] {
                ImGui::ProgressBar(peak, {-1.0F, 0.0F}, value.c_str());
            }, "microphone-level", SettingRowLayout::Stacked);
        }

        /** @brief Identifies the states in which the recorder owns capture or publication. */
        bool RecordingBusy(const EditorMicrophoneRecordingStatus status) noexcept {
            using enum EditorMicrophoneRecordingStatus;
            return status == Starting || status == Recording || status == Saving;
        }

        /** @brief Returns whether the shared input owner is occupied by recording. */
        bool RecordingBusy(const IEditorMicrophoneRecorder *recorder) noexcept {
            return recorder && RecordingBusy(recorder->RecordingStatus());
        }

        /** @brief Keeps the live status and stop action visible until the capture owner detaches. */
        void DrawMicrophoneTest(SettingsAudioTab &audio, const EditorGuiContext &ctx, IEditorMicrophonePermission &microphone) {
            using enum EditorMicrophoneTestStatus;
            const auto status = microphone.TestStatus();
            const bool active = status == Starting || status == Capturing;
            if (!active && microphone.Status() != EditorMicrophonePermissionStatus::Granted)
                return;
            const auto &label = SettingsModal::kTextScope.Text(ctx.localization, "audio.microphone.test");
            const auto &description = SettingsModal::kTextScope.Text(ctx.localization, MicrophoneTestKey(status));
            const auto &scan = SettingsModal::kTextScope.Text(ctx.localization, "audio.microphone.scan");
            const auto &action =
                SettingsModal::kTextScope.Text(ctx.localization, active ? "audio.microphone.stop" : "audio.microphone.start");
            if (!active)
                DrawMicrophoneInput(audio, ctx, microphone);
            SettingRow(label.c_str(), description.c_str(), ctx.theme.fonts, [&audio, &microphone, active, &action, &scan] {
                if (!active)
                    DrawMicrophoneStart(audio, microphone, scan, action);
                else if (Button({.label = action.c_str(), .variant = ButtonVariant::Secondary}))
                    microphone.StopTest();
            }, "microphone-test", SettingRowLayout::Stacked);
            if (status == Capturing)
                DrawMicrophoneLevel(ctx, microphone.TestPeakLevel());
        }

        /** @brief Uses distinct status messages for capture and publication. */
        const char *RecordingStatusKey(const EditorMicrophoneRecordingStatus status) noexcept {
            using enum EditorMicrophoneRecordingStatus;
            switch (status) {
                case Idle:
                    return "audio.microphone.recording.description";
                case Starting:
                    return "audio.microphone.recording.starting";
                case Recording:
                    return "audio.microphone.recording.active";
                case Saving:
                    return "audio.microphone.recording.saving";
                case Saved:
                    return "audio.microphone.recording.saved";
                case Failed:
                    return "audio.microphone.recording.failed";
                case PermissionDenied:
                    return "audio.microphone.recording.permission_denied";
                case DeviceLost:
                    return "audio.microphone.recording.device_lost";
                case InsufficientSpace:
                    return "audio.microphone.recording.insufficient_space";
            }
            return "audio.microphone.recording.description";
        }

        /** @brief Offers save only while capturing and cancel until publication completes. */
        void DrawRecordingStop(const EditorGuiContext &ctx, IEditorMicrophoneRecorder &recorder) {
            if (recorder.RecordingStatus() == EditorMicrophoneRecordingStatus::Recording) {
                const auto &save = SettingsModal::kTextScope.Text(ctx.localization, "audio.microphone.recording.stop_save");
                if (Button({.label = save.c_str(), .variant = ButtonVariant::Primary}))
                    recorder.SaveRecording();
            }
            const auto &cancel = SettingsModal::kTextScope.Text(ctx.localization, "audio.microphone.recording.cancel");
            if (Button({.label = cancel.c_str(), .variant = ButtonVariant::Secondary}))
                recorder.CancelRecording();
        }

        /** @brief Starts only from a selected input and an active writable project. */
        void DrawRecordingStart(const SettingsAudioTab &audio, const EditorGuiContext &ctx, IEditorMicrophoneRecorder &recorder,
                                const IEditorMicrophonePermission &permission) {
            const auto &start = SettingsModal::kTextScope.Text(ctx.localization, "audio.microphone.recording.start");
            const bool selected =
                audio.microphoneInput >= 0 && static_cast<std::size_t>(audio.microphoneInput) < permission.Inputs().size();
            if (Button({.label = start.c_str(), .variant = ButtonVariant::Primary, .enabled = selected && recorder.CanRecord()}))
                recorder.StartRecording(static_cast<std::size_t>(audio.microphoneInput), audio.recordingPath);
        }

        /** @brief Adds the published asset path only after a successful save. */
        std::string RecordingDescription(const EditorGuiContext &ctx, const IEditorMicrophoneRecorder &recorder,
                                         const EditorMicrophoneRecordingStatus status) {
            auto description = SettingsModal::kTextScope.Text(ctx.localization, RecordingStatusKey(status));
            if (status == EditorMicrophoneRecordingStatus::Saved) {
                description += ' ';
                description += recorder.SavedRecordingPath();
            }
            return description;
        }

        /** @brief Records from the chosen endpoint into a new project asset. */
        void DrawMicrophoneRecording(SettingsAudioTab &audio, const EditorGuiContext &ctx) {
            auto *recorder = ctx.microphoneRecorder;
            auto *permission = ctx.microphonePermission;
            if (!recorder || !permission)
                return;
            const auto status = recorder->RecordingStatus();
            const bool busy = RecordingBusy(status);
            const bool granted = permission->Status() == EditorMicrophonePermissionStatus::Granted;
            if (status == EditorMicrophoneRecordingStatus::Idle && !granted)
                return;
            const auto &label = SettingsModal::kTextScope.Text(ctx.localization, "audio.microphone.recording.title");
            const auto description = RecordingDescription(ctx, *recorder, status);
            if (!busy && granted) {
                const auto &path = SettingsModal::kTextScope.Text(ctx.localization, "audio.microphone.recording.path");
                SettingRow(path.c_str(), "", ctx.theme.fonts, [&] {
                    (void)InputTextControl(path.c_str(), "##microphone-recording-path", audio.recordingPath, 201, ctx.theme.fonts);
                }, "microphone-recording-path", SettingRowLayout::Stacked);
            }
            SettingRow(label.c_str(), description.c_str(), ctx.theme.fonts, [&] {
                if (busy)
                    DrawRecordingStop(ctx, *recorder);
                else if (granted)
                    DrawRecordingStart(audio, ctx, *recorder, *permission);
            }, "microphone-recording", SettingRowLayout::Stacked);
            if (status == EditorMicrophoneRecordingStatus::Recording)
                DrawMicrophoneLevel(ctx, recorder->RecordingPeakLevel());
        }
    }  // namespace

    void DrawAudio(SettingsState &st, const EditorGuiContext &ctx) {
        const std::array<std::string, 3> deviceText = {SettingsModal::kTextScope.Text(ctx.localization, "audio.system_default"),
                                                       SettingsModal::kTextScope.Text(ctx.localization, "audio.headphones"),
                                                       SettingsModal::kTextScope.Text(ctx.localization, "audio.speakers")};
        const std::array<const char *, 3> kDevices = {deviceText[0].c_str(), deviceText[1].c_str(), deviceText[2].c_str()};
        const std::string sectionTitle = SettingsModal::kTextScope.Text(ctx.localization, "nav.audio");
        SectionTitle(sectionTitle.c_str(), ctx.theme.fonts);
        const std::string outputGroup = SettingsModal::kTextScope.Text(ctx.localization, "audio.output_group");
        SettingGroup(outputGroup.c_str(), ctx.theme.fonts, true);
        const std::string volumeLabel = SettingsModal::kTextScope.Text(ctx.localization, "audio.master_volume");
        const std::string volumeDescription = SettingsModal::kTextScope.Text(ctx.localization, "audio.master_volume.description");
        const std::string deviceLabel = SettingsModal::kTextScope.Text(ctx.localization, "audio.output_device");
        const std::string deviceDescription = SettingsModal::kTextScope.Text(ctx.localization, "audio.output_device.description");
        const std::string enabledLabel = SettingsModal::kTextScope.Text(ctx.localization, "audio.enable_in_editor");
        const std::string enabledDescription = SettingsModal::kTextScope.Text(ctx.localization, "audio.enable_in_editor.description");
        SettingRow(volumeLabel.c_str(), volumeDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &volumeLabel]() {
            SliderIntControl(volumeLabel.c_str(), "##volume", &st.audio.masterVolume, 0, 100, SliderValueFormat::Integer, ctx.theme.fonts);
        });
        SettingRow(deviceLabel.c_str(), deviceDescription.c_str(), ctx.theme.fonts, [&st, &ctx, kDevices, &deviceLabel]() {
            (void)ComboControl(deviceLabel.c_str(), "##audio-device", &st.audio.audioOutputDevice, kDevices.data(),
                               kDevices.size(), ctx.theme.fonts);
        });
        SettingRow(enabledLabel.c_str(), enabledDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &enabledLabel]() {
            (void)ToggleControl(enabledLabel.c_str(), "audio-enabled", &st.audio.audioEnabled, ctx.theme.fonts);
        });
        DrawMicrophonePermission(ctx);
        if (ctx.microphonePermission && !RecordingBusy(ctx.microphoneRecorder))
            DrawMicrophoneTest(st.audio, ctx, *ctx.microphonePermission);
        DrawMicrophoneRecording(st.audio, ctx);
        DrawMicrophoneMonitor(st.audio, ctx);
    }

    void DrawNetwork(SettingsState &st, const EditorGuiContext &ctx) {
        const std::string sectionTitle = SettingsModal::kTextScope.Text(ctx.localization, "nav.network");
        SectionTitle(sectionTitle.c_str(), ctx.theme.fonts);
        const std::string multiplayerGroup = SettingsModal::kTextScope.Text(ctx.localization, "network.multiplayer_group");
        SettingGroup(multiplayerGroup.c_str(), ctx.theme.fonts, true);
        const std::string clientsLabel = SettingsModal::kTextScope.Text(ctx.localization, "network.max_preview_clients");
        const std::string clientsDescription = SettingsModal::kTextScope.Text(ctx.localization, "network.max_preview_clients.description");
        const std::string latencyLabel = SettingsModal::kTextScope.Text(ctx.localization, "network.simulate_latency");
        const std::string latencyDescription = SettingsModal::kTextScope.Text(ctx.localization, "network.simulate_latency.description");
        SettingRow(clientsLabel.c_str(), clientsDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &clientsLabel]() {
            InputIntControl(clientsLabel.c_str(), "##max-clients", &st.network.maxPreviewClients, ctx.theme.fonts);
        });
        SettingRow(latencyLabel.c_str(), latencyDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &latencyLabel]() {
            SliderIntControl(latencyLabel.c_str(), "##latency", &st.network.simulatedLatencyMs, 0,
                             static_cast<int>(Network::NetworkPreviewPreferences::MaximumSimulatedLatencyMilliseconds),
                             SliderValueFormat::Milliseconds, ctx.theme.fonts);
        });
    }

    void DrawPackages(SettingsState &st, const EditorGuiContext &ctx) {
        const std::string sectionTitle = SettingsModal::kTextScope.Text(ctx.localization, "nav.packages");
        SectionTitle(sectionTitle.c_str(), ctx.theme.fonts);
        const std::string downloadGroup = SettingsModal::kTextScope.Text(ctx.localization, "packages.download_group");
        SettingGroup(downloadGroup.c_str(), ctx.theme.fonts, true);
        const std::string threadsLabel = SettingsModal::kTextScope.Text(ctx.localization, "packages.download_threads");
        const std::string threadsDescription = SettingsModal::kTextScope.Text(ctx.localization, "packages.download_threads.description");
        SettingRow(threadsLabel.c_str(), threadsDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &threadsLabel]() {
            InputIntControl(threadsLabel.c_str(), "##download-threads", &st.packages.downloadThreads, ctx.theme.fonts);
        });
    }

    void DrawDiagnostics(SettingsState &st, const EditorGuiContext &ctx) {
        const std::array<std::string, 4> logLevelText = {SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.debug"),
                                                         SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.info"),
                                                         SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.warning"),
                                                         SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.error")};
        const std::array<const char *, 4> kLogLevels = {logLevelText[0].c_str(), logLevelText[1].c_str(), logLevelText[2].c_str(),
                                                        logLevelText[3].c_str()};
        const std::string sectionTitle = SettingsModal::kTextScope.Text(ctx.localization, "nav.diagnostics");
        SectionTitle(sectionTitle.c_str(), ctx.theme.fonts);
        const std::string loggingGroup = SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.logging_group");
        SettingGroup(loggingGroup.c_str(), ctx.theme.fonts, true);
        const std::string logLevelLabel = SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.log_level");
        const std::string logLevelDescription = SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.log_level.description");
        const std::string writeLogLabel = SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.write_log");
        const std::string writeLogDescription = SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.write_log.description");
        const std::string captureLabel = SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.auto_capture");
        const std::string captureDescription = SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.auto_capture.description");
        const std::string thresholdLabel = SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.stutter_threshold");
        const std::string thresholdDescription =
            SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.stutter_threshold.description");
        SettingRow(logLevelLabel.c_str(), logLevelDescription.c_str(), ctx.theme.fonts, [&st, &ctx, kLogLevels, &logLevelLabel]() {
            (void)ComboControl(logLevelLabel.c_str(), "##log-level", &st.diagnostics.consoleLogLevel, kLogLevels.data(),
                               kLogLevels.size(), ctx.theme.fonts);
        });
        SettingRow(writeLogLabel.c_str(), writeLogDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &writeLogLabel]() {
            (void)ToggleControl(writeLogLabel.c_str(), "write-log", &st.diagnostics.writeLogToFile, ctx.theme.fonts);
        });
        const std::string profilerGroup = SettingsModal::kTextScope.Text(ctx.localization, "diagnostics.profiler_group");
        SettingGroup(profilerGroup.c_str(), ctx.theme.fonts);
        SettingRow(captureLabel.c_str(), captureDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &captureLabel]() {
            (void)ToggleControl(captureLabel.c_str(), "capture-stutter", &st.diagnostics.autoCaptureStutter, ctx.theme.fonts);
        });
        SettingRow(thresholdLabel.c_str(), thresholdDescription.c_str(), ctx.theme.fonts, [&st, &ctx, &thresholdLabel]() {
            InputFloatControl(thresholdLabel.c_str(), "##stutter", &st.diagnostics.stutterThresholdMs, ctx.theme.fonts);
        });
    }

    void DrawContent(SettingsState &st, const EditorGuiContext &ctx) {
        switch (static_cast<SettingsTab>(st.activeTab)) {
            using enum SettingsTab;
            case General:
                DrawGeneral(st, ctx);
                break;
            case Configuration:
                DrawConfiguration(st, ctx, "configuration.title");
                break;
            case ProjectConfiguration:
                DrawConfiguration(st, ctx, "configuration.project_title");
                break;
            case Accessibility:
                DrawConfiguration(st, ctx, "accessibility.gameplay_title");
                break;
            case Appearance:
                DrawAppearance(st, ctx);
                break;
            case Input:
                DrawInput(st, ctx);
                break;
            case CodeEditorAppearance:
                DrawCodeEditorAppearance(st, ctx);
                break;
            case Keymaps:
                DrawKeymaps(st, ctx);
                break;
            case Rendering:
                DrawRendering(st, ctx);
                break;
            case Audio:
                DrawAudio(st, ctx);
                break;
            case Network:
                DrawNetwork(st, ctx);
                break;
            case Navigation:
                DrawNavigationSettings(st, ctx);
                break;
            case Prefab:
                DrawPrefabSettings(st, ctx);
                break;
            case Packages:
                DrawPackages(st, ctx);
                break;
            case Updates:
                DrawUpdates(st, ctx);
                break;
            case Diagnostics:
                DrawDiagnostics(st, ctx);
                break;
            case Collision:
                DrawCollision(st, ctx);
                break;
            case ExtensionPages:
                if (st.extensionPages)
                    st.extensionPages->DrawSettings();
                break;
            case Plugins:
                DrawPlugins(st, ctx);
                break;
            default:
                break;
        }
    }

}  // namespace Horo::Editor::SettingsModalInternal
