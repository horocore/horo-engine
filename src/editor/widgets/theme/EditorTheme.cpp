#include "Horo/Editor/EditorTheme.h"

#include "JsonUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <imgui.h>
#include <imgui_internal.h>
#include <initializer_list>
#include <nlohmann/json.hpp>
#include <optional>
#include <ranges>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Horo::Editor::Theme {
    namespace {
        using namespace DesignSystem;

        void ApplyHoroDark(ImGuiStyle &style);  // forward — defined below
        void ApplyMidnight(ImGuiStyle &style);  // forward — defined below
        void ApplyLight(ImGuiStyle &style);     // forward — defined below

        /** @brief Authored and projected theme layers owned by a single GUI context. */
        struct VisualThemeState final {
            ImGuiContext *context{};
            VisualPreferences preferences;
            std::optional<std::array<ImVec4, ImGuiCol_COUNT>> nativeBase;
            std::optional<ImGuiStyle> layoutBase;
            float layoutScale{1.0F};
            DesignTokens unscaled{DefaultDesignTokens()};
            DesignTokens tokens{DefaultDesignTokens()};
            std::vector<ThemeEntry> themes;
            int activeTheme{};
            Preset preset{Preset::HoroDark};
        };

        /** @brief Caches only the current borrow to keep token reads off the hook scan path. */
        VisualThemeState *&ActiveVisualContext() noexcept {
            static VisualThemeState *active{};
            return active;
        }

        /** @brief Releases the exact hook's state before its context address can be reused. */
        void ReleaseVisualContext(ImGuiContext *, ImGuiContextHook *hook) {
            auto *state = static_cast<VisualThemeState *>(std::exchange(hook->UserData, nullptr));
            if (ActiveVisualContext() == state)
                ActiveVisualContext() = nullptr;
            IM_DELETE(state);
        }

        /** @brief Resolves the active context's shutdown-owned state without touching a suspended context's style. */
        VisualThemeState &VisualState() noexcept {
            static VisualThemeState fallback;
            auto *const context = ImGui::GetCurrentContext();
            if (!context)
                return fallback;
            auto *&active = ActiveVisualContext();
            if (active && active->context == context)
                return *active;
            for (const auto &hook : context->Hooks) {
                if (hook.Callback == ReleaseVisualContext) {
                    active = static_cast<VisualThemeState *>(hook.UserData);
                    return active ? *active : fallback;
                }
            }
            ImGuiContextHook hook{};
            hook.Type = ImGuiContextHookType_Shutdown;
            hook.Callback = ReleaseVisualContext;
            active = IM_NEW(VisualThemeState)();
            active->context = context;
            hook.UserData = active;
            ImGui::AddContextHook(context, &hook);
            return *active;
        }

        /** @brief Supplies the shared opaque palette for readable text, controls, and focus across both theme layers. */
        constexpr ColorTokens HighContrastColors() noexcept {
            return {
                .surfaceRoot = {0.0F, 0.0F, 0.0F, 1.0F},
                .surfaceWindow = {0.04F, 0.04F, 0.04F, 1.0F},
                .surfacePanel = {0.08F, 0.08F, 0.08F, 1.0F},
                .surfaceRaised = {0.13F, 0.13F, 0.13F, 1.0F},
                .surfaceHover = {0.22F, 0.22F, 0.22F, 1.0F},
                .border = {0.72F, 0.72F, 0.72F, 1.0F},
                .borderStrong = {0.93F, 0.93F, 0.93F, 1.0F},
                .textPrimary = {1.0F, 1.0F, 1.0F, 1.0F},
                .textMuted = {0.86F, 0.86F, 0.86F, 1.0F},
                .textDim = {0.78F, 0.78F, 0.78F, 1.0F},
                .actionPrimary = {0.02F, 0.31F, 0.55F, 1.0F},
                .actionPrimaryHover = {0.03F, 0.36F, 0.59F, 1.0F},
                .actionPrimaryActive = {0.02F, 0.25F, 0.46F, 1.0F},
                .actionPrimarySoft = {0.07F, 0.24F, 0.38F, 1.0F},
                .statusOk = {0.58F, 1.0F, 0.70F, 1.0F},
                .statusWarn = {1.0F, 0.85F, 0.40F, 1.0F},
                .statusError = {1.0F, 0.65F, 0.66F, 1.0F},
                .textOnActionPrimary = {1.0F, 1.0F, 1.0F, 1.0F},
            };
        }

        void ResolveActiveTokens() {
            auto &state = VisualState();
            state.tokens = state.unscaled;
            ApplyGlobalUiScale(state.tokens, state.layoutScale);
            if (state.preferences.highContrast) {
                state.tokens.colors = HighContrastColors();
                state.tokens.sourceSyntax = {};
            }
            state.tokens.motion.reduceMotion |= state.preferences.reduceMotion;
        }

        /** @brief Restores exactly the metric members scaled by the pinned ImGui style API and editor border policy. */
        void CopyNativeMetrics(ImGuiStyle &to, const ImGuiStyle &from) noexcept {
            constexpr std::array vectors{&ImGuiStyle::WindowPadding,        &ImGuiStyle::WindowMinSize,
                                         &ImGuiStyle::FramePadding,         &ImGuiStyle::ItemSpacing,
                                         &ImGuiStyle::ItemInnerSpacing,     &ImGuiStyle::CellPadding,
                                         &ImGuiStyle::TouchExtraPadding,    &ImGuiStyle::SeparatorTextPadding,
                                         &ImGuiStyle::DisplayWindowPadding, &ImGuiStyle::DisplaySafeAreaPadding};
            constexpr std::array scalars{&ImGuiStyle::WindowRounding,
                                         &ImGuiStyle::ChildRounding,
                                         &ImGuiStyle::PopupRounding,
                                         &ImGuiStyle::FrameRounding,
                                         &ImGuiStyle::IndentSpacing,
                                         &ImGuiStyle::ColumnsMinSpacing,
                                         &ImGuiStyle::ScrollbarSize,
                                         &ImGuiStyle::ScrollbarRounding,
                                         &ImGuiStyle::GrabMinSize,
                                         &ImGuiStyle::GrabRounding,
                                         &ImGuiStyle::LogSliderDeadzone,
                                         &ImGuiStyle::TabRounding,
                                         &ImGuiStyle::TabMinWidthForCloseButton,
                                         &ImGuiStyle::TabBarOverlineSize,
                                         &ImGuiStyle::MouseCursorScale,
                                         &ImGuiStyle::FrameBorderSize,
                                         &ImGuiStyle::ChildBorderSize,
                                         &ImGuiStyle::WindowBorderSize,
                                         &ImGuiStyle::PopupBorderSize,
                                         &ImGuiStyle::TabBorderSize};
            for (const auto field : vectors)
                to.*field = from.*field;
            for (const auto field : scalars)
                to.*field = from.*field;
        }

        /** @brief Rechecks the current atlas even when the requested geometry scale is unchanged. */
        void ApplyNativeFontScale(const float scale) noexcept {
            auto &io = ImGui::GetIO();
            float fontPixels = FontPx::Sans;
            // ImGui uses the first atlas face when there is no explicit default. Startup may still have an empty atlas.
            const auto *font = io.FontDefault;
            if (!font && io.Fonts && !io.Fonts->Fonts.empty())
                font = io.Fonts->Fonts.front();
            if (font) {
                if (font->FontSize > 0.0F)
                    fontPixels = font->FontSize;
                // Startup applies the theme before the renderer builds the atlas.
                else if (font->ConfigData && font->ConfigData->SizePixels > 0.0F)
                    fontPixels = font->ConfigData->SizePixels;
                fontPixels *= font->Scale;
            }
            io.FontGlobalScale = std::max(scale, 16.0F / std::max(1.0F, fontPixels));
        }

        /** @brief Keeps native control geometry and font scale in the same logical units as the current tokens. */
        void ApplyNativeLayout(ImGuiStyle &style) noexcept {
            auto &state = VisualState();
            if (!state.layoutBase)
                state.layoutBase = style;
            CopyNativeMetrics(style, *state.layoutBase);
            const auto &tokens = GetActiveTokens();
            const float scale = tokens.sizes.uiScale;
            if (scale != 1.0F)
                style.ScaleAllSizes(scale);
            // ImGui rounds scaled sizes down to whole pixels, which can collapse its software cursor.
            style.MouseCursorScale = state.layoutBase->MouseCursorScale * scale;
            style.FrameBorderSize *= scale;
            style.ChildBorderSize *= scale;
            style.WindowBorderSize *= scale;
            style.PopupBorderSize *= scale;
            style.TabBorderSize *= scale;
            style.FrameRounding = tokens.radii.control;
            style.GrabRounding = tokens.radii.control;
            style.ChildRounding = tokens.radii.card;
            style.PopupRounding = tokens.radii.modal;
            ApplyNativeFontScale(scale);
        }

        /** @brief Restores the exact authored native colours before another theme or preference is selected. */
        void RestoreNativePalette(ImGuiStyle &style) noexcept {
            auto &base = VisualState().nativeBase;
            if (base) {
                std::ranges::copy(*base, style.Colors);
                base.reset();
            }
        }

        /** @brief Projects the same semantic palette to native text, window surfaces, controls and interaction states. */
        void ApplyNativeContrast(ImGuiStyle &style) noexcept {
            auto &state = VisualState();
            if (!state.preferences.highContrast)
                return;
            std::ranges::copy(style.Colors, state.nativeBase.emplace().begin());
            const auto c = HighContrastColors();
            const auto assign = [&style](const ImVec4 color, const std::initializer_list<ImGuiCol> roles) {
                for (const ImGuiCol role : roles)
                    style.Colors[role] = color;
            };
            assign(c.textPrimary, {ImGuiCol_Text, ImGuiCol_CheckMark, ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive, ImGuiCol_NavCursor,
                                   ImGuiCol_DragDropTarget});
            assign(c.textPrimary, {ImGuiCol_TextLink, ImGuiCol_PlotLines, ImGuiCol_PlotHistogram});
            assign(c.statusWarn, {ImGuiCol_PlotLinesHovered, ImGuiCol_PlotHistogramHovered});
            assign(c.textDim, {ImGuiCol_TextDisabled});
            assign(c.surfaceRoot, {ImGuiCol_WindowBg, ImGuiCol_TitleBg, ImGuiCol_TitleBgCollapsed});
            assign(c.surfaceWindow, {ImGuiCol_ChildBg, ImGuiCol_MenuBarBg, ImGuiCol_TabDimmed, ImGuiCol_ScrollbarBg});
            assign(c.surfacePanel, {ImGuiCol_PopupBg, ImGuiCol_TableHeaderBg, ImGuiCol_Tab});
            assign(c.surfaceRaised, {ImGuiCol_FrameBg, ImGuiCol_Button, ImGuiCol_Header, ImGuiCol_TitleBgActive});
            assign(c.surfaceHover, {ImGuiCol_FrameBgHovered, ImGuiCol_ButtonHovered, ImGuiCol_HeaderHovered, ImGuiCol_TabHovered});
            assign(c.actionPrimaryActive, {ImGuiCol_FrameBgActive, ImGuiCol_ButtonActive, ImGuiCol_HeaderActive, ImGuiCol_TabSelected,
                                           ImGuiCol_TabDimmedSelected, ImGuiCol_TextSelectedBg});
            assign(c.border, {ImGuiCol_Border, ImGuiCol_Separator, ImGuiCol_TableBorderLight, ImGuiCol_ScrollbarGrab, ImGuiCol_ResizeGrip});
            assign(c.borderStrong, {ImGuiCol_TableBorderStrong, ImGuiCol_SeparatorHovered, ImGuiCol_SeparatorActive,
                                    ImGuiCol_ScrollbarGrabHovered, ImGuiCol_ScrollbarGrabActive, ImGuiCol_ResizeGripHovered,
                                    ImGuiCol_ResizeGripActive, ImGuiCol_TabSelectedOverline, ImGuiCol_TabDimmedSelectedOverline});
        }

        void InstallUnscaledTokens(DesignTokens tokens) {
            VisualState().unscaled = std::move(tokens);
            ResolveActiveTokens();
        }

        /** @brief Light theme design tokens — surface colors inverted, accents unchanged. */
        void ApplyLightDesignTokens() {
            DesignTokens tokens = DefaultDesignTokens();
            tokens.colors = ColorTokens{
                ImVec4{0.941F, 0.937F, 0.929F, 1.0F},   // surfaceRoot
                ImVec4{0.961F, 0.957F, 0.953F, 1.0F},   // surfaceWindow
                ImVec4{0.929F, 0.925F, 0.918F, 1.0F},   // surfacePanel
                ImVec4{0.902F, 0.898F, 0.890F, 1.0F},   // surfaceRaised
                ImVec4{0.867F, 0.863F, 0.855F, 1.0F},   // surfaceHover
                ImVec4{0.784F, 0.780F, 0.773F, 1.0F},   // border
                ImVec4{0.659F, 0.655F, 0.647F, 1.0F},   // borderStrong
                ImVec4{0.125F, 0.129F, 0.137F, 1.0F},   // textPrimary
                ImVec4{0.333F, 0.329F, 0.322F, 1.0F},   // textMuted
                ImVec4{0.376F, 0.373F, 0.365F, 1.0F},   // textDim
                ImVec4{0.016F, 0.647F, 0.988F, 1.0F},   // actionPrimary
                ImVec4{0.180F, 0.706F, 0.992F, 1.0F},   // actionPrimaryHover
                tokens.colors.actionPrimaryActive,      // Same pressed blue as Horo Dark.
                ImVec4{0.016F, 0.647F, 0.988F, 0.15F},  // actionPrimarySoft
                ImVec4{0.373F, 0.722F, 0.541F, 1.0F},   // statusOk
                ImVec4{0.910F, 0.639F, 0.239F, 1.0F},   // statusWarn
                ImVec4{0.831F, 0.322F, 0.290F, 1.0F},   // statusError
                ImVec4{0.071F, 0.082F, 0.102F, 1.0F},   // textOnActionPrimary
            };
            InstallUnscaledTokens(std::move(tokens));
        }

        /** @brief Midnight theme design tokens — dark surface with purple accents. */
        void ApplyMidnightDesignTokens() {
            DesignTokens tokens = DefaultDesignTokens();
            tokens.colors = ColorTokens{
                ImVec4{0.027F, 0.039F, 0.063F, 1.0F},   // surfaceRoot
                ImVec4{0.047F, 0.063F, 0.094F, 1.0F},   // surfaceWindow
                ImVec4{0.059F, 0.078F, 0.110F, 1.0F},   // surfacePanel
                ImVec4{0.086F, 0.106F, 0.149F, 1.0F},   // surfaceRaised
                ImVec4{0.106F, 0.125F, 0.173F, 1.0F},   // surfaceHover
                ImVec4{0.149F, 0.169F, 0.216F, 1.0F},   // border
                ImVec4{0.212F, 0.231F, 0.278F, 1.0F},   // borderStrong
                ImVec4{0.867F, 0.855F, 0.898F, 1.0F},   // textPrimary
                ImVec4{0.600F, 0.580F, 0.640F, 1.0F},   // textMuted
                ImVec4{0.565F, 0.545F, 0.604F, 1.0F},   // textDim
                ImVec4{0.447F, 0.282F, 0.847F, 1.0F},   // actionPrimary
                ImVec4{0.510F, 0.360F, 0.880F, 1.0F},   // actionPrimaryHover
                ImVec4{0.369F, 0.220F, 0.749F, 1.0F},   // actionPrimaryActive
                ImVec4{0.447F, 0.282F, 0.847F, 0.15F},  // actionPrimarySoft
                ImVec4{0.373F, 0.722F, 0.541F, 1.0F},   // statusOk
                ImVec4{0.910F, 0.639F, 0.239F, 1.0F},   // statusWarn
                ImVec4{0.831F, 0.322F, 0.290F, 1.0F},   // statusError
                ImVec4{1.000F, 1.000F, 1.000F, 1.0F},   // textOnActionPrimary
            };
            InstallUnscaledTokens(std::move(tokens));
        }

        // ── Built-in theme definitions ───────────────────────────────────
        void ApplyColorsToStyle(const std::unordered_map<std::string, ImVec4, ThemeStringHash, std::equal_to<>> &colors,
                                ImGuiStyle &style) {
            ImVec4 *const c = style.Colors;
            auto get = [&](const char *key, const ImVec4 fallback) {
                const auto it = colors.find(key);
                return it != colors.end() ? it->second : fallback;
            };

            c[ImGuiCol_WindowBg] = get("WindowBg", ImVec4{0.039F, 0.047F, 0.059F, 1.0F});
            c[ImGuiCol_ChildBg] = get("ChildBg", ImVec4{0.071F, 0.082F, 0.102F, 1.0F});
            c[ImGuiCol_PopupBg] = get("PopupBg", ImVec4{0.071F, 0.082F, 0.102F, 1.0F});
            c[ImGuiCol_FrameBg] = get("FrameBg", ImVec4{0.122F, 0.141F, 0.169F, 1.0F});
            c[ImGuiCol_FrameBgHovered] = get("FrameBgHovered", ImVec4{0.137F, 0.157F, 0.188F, 1.0F});
            c[ImGuiCol_FrameBgActive] = get("FrameBgActive", ImVec4{0.137F, 0.157F, 0.188F, 1.0F});
            c[ImGuiCol_Button] = get("Button", ImVec4{0.122F, 0.141F, 0.169F, 1.0F});
            c[ImGuiCol_ButtonHovered] = get("ButtonHovered", ImVec4{0.016F, 0.647F, 0.988F, 0.14F});
            c[ImGuiCol_ButtonActive] = get("ButtonActive", ImVec4{0.016F, 0.647F, 0.988F, 0.24F});
            c[ImGuiCol_Text] = get("Text", ImVec4{0.910F, 0.894F, 0.851F, 1.0F});
            c[ImGuiCol_TextDisabled] = get("TextDisabled", ImVec4{0.369F, 0.357F, 0.329F, 1.0F});
            c[ImGuiCol_Border] = get("Border", ImVec4{0.165F, 0.184F, 0.216F, 1.0F});
            c[ImGuiCol_BorderShadow] = get("BorderShadow", ImVec4{0.0F, 0.0F, 0.0F, 0.0F});
            c[ImGuiCol_ScrollbarBg] = get("ScrollbarBg", ImVec4{0.0F, 0.0F, 0.0F, 0.0F});
            c[ImGuiCol_ScrollbarGrab] = get("ScrollbarGrab", ImVec4{0.227F, 0.251F, 0.286F, 1.0F});
            c[ImGuiCol_ScrollbarGrabHovered] = get("ScrollbarGrabHovered", ImVec4{0.369F, 0.357F, 0.329F, 1.0F});
            c[ImGuiCol_ScrollbarGrabActive] = get("ScrollbarGrabActive", ImVec4{0.910F, 0.894F, 0.851F, 1.0F});
            c[ImGuiCol_CheckMark] = get("CheckMark", ImVec4{0.016F, 0.647F, 0.988F, 1.0F});
            c[ImGuiCol_SliderGrab] = get("SliderGrab", ImVec4{0.016F, 0.647F, 0.988F, 1.0F});
            c[ImGuiCol_SliderGrabActive] = get("SliderGrabActive", ImVec4{0.149F, 0.714F, 0.992F, 1.0F});
            c[ImGuiCol_Header] = get("Header", ImVec4{0.016F, 0.647F, 0.988F, 0.14F});
            c[ImGuiCol_HeaderHovered] = get("HeaderHovered", ImVec4{0.137F, 0.157F, 0.188F, 1.0F});
            c[ImGuiCol_HeaderActive] = get("HeaderActive", ImVec4{0.137F, 0.157F, 0.188F, 1.0F});
            c[ImGuiCol_ResizeGrip] = get("ResizeGrip", ImVec4{0.016F, 0.647F, 0.988F, 0.25F});
            c[ImGuiCol_ResizeGripHovered] = get("ResizeGripHovered", ImVec4{0.016F, 0.647F, 0.988F, 0.67F});
            c[ImGuiCol_ResizeGripActive] = get("ResizeGripActive", ImVec4{0.016F, 0.647F, 0.988F, 1.0F});
            c[ImGuiCol_PlotLines] = get("PlotLines", ImVec4{0.016F, 0.647F, 0.988F, 1.0F});
            c[ImGuiCol_PlotHistogram] = get("PlotHistogram", ImVec4{0.016F, 0.647F, 0.988F, 1.0F});
            c[ImGuiCol_TableBorderStrong] = get("TableBorderStrong", ImVec4{0.165F, 0.184F, 0.216F, 1.0F});
            c[ImGuiCol_TableBorderLight] = get("TableBorderLight", ImVec4{0.165F, 0.184F, 0.216F, 0.5F});
        }

        std::vector<ThemeEntry> &ThemeList() {
            return VisualState().themes;
        }

        int &ActiveThemeIndex() {
            return VisualState().activeTheme;
        }

        [[nodiscard]] bool ParseHexColor(const std::string &hex, ImVec4 &color) {
            if (hex.size() != 7U || hex[0] != '#')
                return false;
            const auto hexDigit = [](const char value) {
                if (value >= '0' && value <= '9')
                    return value - '0';
                if (value >= 'a' && value <= 'f')
                    return value - 'a' + 10;
                if (value >= 'A' && value <= 'F')
                    return value - 'A' + 10;
                return -1;
            };

            const std::array digits{hexDigit(hex[1]), hexDigit(hex[2]), hexDigit(hex[3]),
                                    hexDigit(hex[4]), hexDigit(hex[5]), hexDigit(hex[6])};
            if (std::ranges::any_of(digits, [](const int value) {
                return value < 0;
            }))
                return false;
            const auto red = digits[0] * 16 + digits[1];
            const auto green = digits[2] * 16 + digits[3];
            const auto blue = digits[4] * 16 + digits[5];
            color = ImVec4{static_cast<float>(red) / 255.0F, static_cast<float>(green) / 255.0F, static_cast<float>(blue) / 255.0F, 1.0F};
            return true;
        }

        void OverrideFloat(const nlohmann::json &object, const char *key, float &target) {
            const auto found = object.find(key);
            if (found != object.end() && found->is_number()) {
                const float value = found->get<float>();
                if (std::isfinite(value) && value >= 0.0F)
                    target = value;
            }
        }

        void OverrideComponentMetrics(const nlohmann::json &object, ComponentSizeMetrics &metrics) {
            OverrideFloat(object, "fontSize", metrics.fontSize);
            OverrideFloat(object, "paddingX", metrics.paddingX);
            OverrideFloat(object, "paddingY", metrics.paddingY);
            OverrideFloat(object, "minimumHeight", metrics.minimumHeight);
            OverrideFloat(object, "iconSize", metrics.iconSize);
        }

        /** @brief Applies optional semantic source roles without inventing a separate default palette. */
        void ReadSourceSyntaxOverrides(const nlohmann::json &tokenJson, SourceColorTokens &tokens) {
            const auto syntax = tokenJson.find("sourceSyntax");
            if (syntax == tokenJson.end() || !syntax->is_object())
                return;
            const auto overrideColor = [&](const char *key, std::optional<ImVec4> &target) {
                const auto found = syntax->find(key);
                ImVec4 color;
                if (found != syntax->end() && found->is_string() && ParseHexColor(found->get<std::string>(), color))
                    target = color;
            };
            overrideColor("text", tokens.text);
            overrideColor("keyword", tokens.keyword);
            overrideColor("type", tokens.type);
            overrideColor("string", tokens.string);
            overrideColor("number", tokens.number);
            overrideColor("comment", tokens.comment);
            overrideColor("directive", tokens.directive);
            overrideColor("property", tokens.property);
        }

        /** @brief Reads finite bounded host motion settings from the selected user theme. */
        void ReadMotionOverrides(const nlohmann::json &root, MotionTokens &motion) {
            const auto found = root.find("motion");
            if (found == root.end() || !found->is_object())
                return;
            const auto duration = [&](const char *name, float &value) {
                const auto field = found->find(name);
                if (field != found->end() && field->is_number()) {
                    const float candidate = field->get<float>();
                    if (std::isfinite(candidate) && candidate >= 0 && candidate <= 2)
                        value = candidate;
                }
            };
            duration("fast", motion.fast);
            duration("normal", motion.normal);
            duration("slow", motion.slow);
            duration("hover", motion.hover);
            duration("press", motion.press);
            duration("focus", motion.focus);
            duration("modal", motion.modal);
            if (const auto field = found->find("reduceMotion"); field != found->end() && field->is_boolean())
                motion.reduceMotion = field->get<bool>();
        }

        void ReadDesignTokenOverrides(const nlohmann::json &root, DesignTokens &tokens) {
            const auto tokenIt = root.find("tokens");
            if (tokenIt == root.end() || !tokenIt->is_object())
                return;
            const nlohmann::json &tokenJson = *tokenIt;

            if (const auto sizesIt = tokenJson.find("componentSizes"); sizesIt != tokenJson.end() && sizesIt->is_object()) {
                constexpr std::array<const char *, 5> names{"xs", "s", "m", "l", "xl"};
                for (std::size_t index = 0; index < names.size(); ++index) {
                    const auto metricsIt = sizesIt->find(names[index]);
                    if (metricsIt != sizesIt->end() && metricsIt->is_object())
                        OverrideComponentMetrics(*metricsIt, tokens.components.sizes[index]);
                }
            }

            if (const auto spacingIt = tokenJson.find("styleSpacing"); spacingIt != tokenJson.end() && spacingIt->is_object()) {
                constexpr std::array<const char *, 5> names{"xs", "s", "m", "l", "xl"};
                for (std::size_t index = 0; index < names.size(); ++index)
                    OverrideFloat(*spacingIt, names[index], tokens.components.spacing[index + 1U]);
            }
            if (const auto spacingIt = tokenJson.find("layoutSpacing"); spacingIt != tokenJson.end() && spacingIt->is_object()) {
                OverrideFloat(*spacingIt, "cardPadding", tokens.spacing.cardPadding);
                OverrideFloat(*spacingIt, "gridGap", tokens.spacing.gridGap);
                OverrideFloat(*spacingIt, "bodyPaddingX", tokens.spacing.bodyPaddingX);
                OverrideFloat(*spacingIt, "bodyPaddingY", tokens.spacing.bodyPaddingY);
                OverrideFloat(*spacingIt, "sidebarPaddingX", tokens.spacing.sidebarPaddingX);
                OverrideFloat(*spacingIt, "sidebarPaddingY", tokens.spacing.sidebarPaddingY);
                OverrideFloat(*spacingIt, "propertyRowGap", tokens.spacing.propertyRowGap);
            }
            if (const auto sizes = tokenJson.find("layoutSizes"); sizes != tokenJson.end() && sizes->is_object()) {
                OverrideFloat(*sizes, "welcomeSideWidth", tokens.sizes.welcomeSideWidth);
                OverrideFloat(*sizes, "welcomePadding", tokens.sizes.welcomePadding);
                OverrideFloat(*sizes, "modalWidth", tokens.sizes.modalWidth);
                OverrideFloat(*sizes, "modalHeight", tokens.sizes.modalHeight);
                OverrideFloat(*sizes, "modalHeaderHeight", tokens.sizes.modalHeaderHeight);
                OverrideFloat(*sizes, "modalFooterHeight", tokens.sizes.modalFooterHeight);
                OverrideFloat(*sizes, "modalSidebarWidth", tokens.sizes.modalSidebarWidth);
                OverrideFloat(*sizes, "settingsWidth", tokens.sizes.settingsWidth);
                OverrideFloat(*sizes, "settingsHeight", tokens.sizes.settingsHeight);
            }

            ReadSourceSyntaxOverrides(tokenJson, tokens.sourceSyntax);

            if (const auto typographyIt = tokenJson.find("typography"); typographyIt != tokenJson.end() && typographyIt->is_object()) {
                OverrideFloat(*typographyIt, "sansBase", tokens.typography.sansBase);
                OverrideFloat(*typographyIt, "sansCompactBase", tokens.typography.sansCompactBase);
                OverrideFloat(*typographyIt, "sansEmphasisBase", tokens.typography.sansEmphasisBase);
                OverrideFloat(*typographyIt, "caption", tokens.typography.caption);
                OverrideFloat(*typographyIt, "label", tokens.typography.label);
                OverrideFloat(*typographyIt, "body", tokens.typography.body);
                OverrideFloat(*typographyIt, "cardTitle", tokens.typography.cardTitle);
                OverrideFloat(*typographyIt, "title", tokens.typography.title);
                OverrideFloat(*typographyIt, "heading", tokens.typography.heading);
                OverrideFloat(*typographyIt, "display", tokens.typography.display);
            }
            if (const auto radiiIt = tokenJson.find("radii"); radiiIt != tokenJson.end() && radiiIt->is_object()) {
                OverrideFloat(*radiiIt, "control", tokens.radii.control);
                OverrideFloat(*radiiIt, "card", tokens.radii.card);
                OverrideFloat(*radiiIt, "modal", tokens.radii.modal);
            }
            ReadMotionOverrides(tokenJson, tokens.motion);
            NormalizeDesignTokens(tokens);
        }

        [[nodiscard]] bool ReadJsonColor(const nlohmann::json &value, ImVec4 &color) {
            if (value.is_string())
                return ParseHexColor(value.get<std::string>(), color);
            if (!value.is_array() || value.size() < 3U || value.size() > 4U)
                return false;
            for (const auto &channel : value) {
                if (!channel.is_number())
                    return false;
            }
            color = ImVec4{value[0].get<float>(), value[1].get<float>(), value[2].get<float>(),
                           value.size() == 4U ? value[3].get<float>() : 1.0F};
            return true;
        }

        void ReadThemeColors(const nlohmann::json &root,
                             std::unordered_map<std::string, ImVec4, ThemeStringHash, std::equal_to<>> &colors) {
            const auto colorsIt = root.find("colors");
            if (colorsIt == root.end() || !colorsIt->is_object())
                return;
            for (const auto &[key, value] : colorsIt->items()) {
                ImVec4 color{};
                if (ReadJsonColor(value, color))
                    colors[key] = color;
            }
        }

        void AppendCustomThemes(const char *additionalPath, const char *userThemesPath) {
            std::vector<std::filesystem::path> scanPaths;
            if (userThemesPath != nullptr && userThemesPath[0] != '\0')
                scanPaths.emplace_back(std::filesystem::u8path(userThemesPath));
            if (additionalPath != nullptr && additionalPath[0] != '\0')
                scanPaths.emplace_back(std::filesystem::u8path(additionalPath));

            for (const auto &dir : scanPaths) {
                std::error_code ec;
                if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec))
                    continue;
                auto cursor = std::filesystem::directory_iterator(dir, ec);
                for (const auto end = std::filesystem::directory_iterator{}; !ec && cursor != end; cursor.increment(ec)) {
                    const auto &entry = *cursor;
                    if (!entry.is_regular_file(ec) || entry.path().extension() != ".json")
                        continue;
                    ThemeEntry theme;
                    const auto encoded = entry.path().generic_u8string();
                    const std::string path{encoded.begin(), encoded.end()};
                    if (LoadThemeFromJson(path.c_str(), theme))
                        ThemeList().push_back(std::move(theme));
                }
            }
        }
    }  // namespace

    const std::vector<ThemeEntry> &GetThemeList() {
        return ThemeList();
    }

    /** @copydoc RegisterPackageTheme */
    bool RegisterPackageTheme(ThemeEntry theme) {
        if (theme.id.empty() || theme.id.size() > 256 || ThemeList().size() >= 256 || theme.isBuiltIn ||
            std::ranges::any_of(ThemeList(), [&](const auto &entry) {
            return entry.id == theme.id;
        }))
            return false;
        ThemeList().push_back(std::move(theme));
        return true;
    }

    /** @copydoc UnregisterPackageTheme */
    void UnregisterPackageTheme(const std::string_view id) {
        const auto found = std::ranges::find(ThemeList(), id, &ThemeEntry::id);
        if (id.empty() || found == ThemeList().end())
            return;
        const auto index = static_cast<int>(found - ThemeList().begin());
        const auto active = GetActiveThemeIndex();
        ThemeList().erase(found);
        int next = active;
        if (active == index)
            next = 0;
        else if (active > index)
            next = active - 1;
        SelectThemeByIndex(next);
    }

    /** @copydoc SelectThemeById */
    bool SelectThemeById(const std::string_view id) {
        if (id.empty())
            return false;
        const auto found = std::ranges::find(ThemeList(), id, &ThemeEntry::id);
        if (found == ThemeList().end())
            return false;
        SelectThemeByIndex(static_cast<int>(found - ThemeList().begin()));
        return true;
    }

    const DesignTokens &GetActiveTokens() {
        return VisualState().tokens;
    }

    namespace {
        /** @brief Constructs the unchanged Midnight built-in palette without publishing it. */
        ThemeEntry MakeMidnightTheme() {
            ThemeEntry e;
            e.name = "Midnight";
            e.isBuiltIn = true;
            e.colors["WindowBg"] = ImVec4{0.027F, 0.039F, 0.063F, 1.0F};
            e.colors["ChildBg"] = ImVec4{0.047F, 0.063F, 0.094F, 1.0F};
            e.colors["PopupBg"] = ImVec4{0.047F, 0.063F, 0.094F, 1.0F};
            e.colors["FrameBg"] = ImVec4{0.086F, 0.106F, 0.149F, 1.0F};
            e.colors["FrameBgHovered"] = ImVec4{0.106F, 0.125F, 0.173F, 1.0F};
            e.colors["FrameBgActive"] = ImVec4{0.106F, 0.125F, 0.173F, 1.0F};
            e.colors["Button"] = ImVec4{0.086F, 0.106F, 0.149F, 1.0F};
            e.colors["ButtonHovered"] = ImVec4{0.447F, 0.282F, 0.847F, 0.18F};
            e.colors["ButtonActive"] = ImVec4{0.447F, 0.282F, 0.847F, 0.28F};
            e.colors["Text"] = ImVec4{0.867F, 0.855F, 0.898F, 1.0F};
            e.colors["TextDisabled"] = ImVec4{0.361F, 0.349F, 0.400F, 1.0F};
            e.colors["Border"] = ImVec4{0.149F, 0.169F, 0.216F, 1.0F};
            e.colors["ScrollbarGrab"] = ImVec4{0.212F, 0.231F, 0.278F, 1.0F};
            e.colors["ScrollbarGrabHovered"] = ImVec4{0.361F, 0.349F, 0.400F, 1.0F};
            e.colors["ScrollbarGrabActive"] = ImVec4{0.867F, 0.855F, 0.898F, 1.0F};
            e.colors["CheckMark"] = ImVec4{0.447F, 0.282F, 0.847F, 1.0F};
            e.colors["SliderGrab"] = ImVec4{0.447F, 0.282F, 0.847F, 1.0F};
            e.colors["SliderGrabActive"] = ImVec4{0.545F, 0.400F, 0.902F, 1.0F};
            e.colors["Header"] = ImVec4{0.447F, 0.282F, 0.847F, 0.18F};
            e.colors["HeaderHovered"] = ImVec4{0.106F, 0.125F, 0.173F, 1.0F};
            e.colors["HeaderActive"] = ImVec4{0.447F, 0.282F, 0.847F, 0.25F};
            e.colors["ResizeGrip"] = ImVec4{0.447F, 0.282F, 0.847F, 0.25F};
            e.colors["ResizeGripHovered"] = ImVec4{0.447F, 0.282F, 0.847F, 0.67F};
            e.colors["ResizeGripActive"] = ImVec4{0.447F, 0.282F, 0.847F, 1.0F};
            e.colors["PlotLines"] = ImVec4{0.447F, 0.282F, 0.847F, 1.0F};
            e.colors["PlotHistogram"] = ImVec4{0.447F, 0.282F, 0.847F, 1.0F};
            e.colors["TableBorderStrong"] = ImVec4{0.149F, 0.169F, 0.216F, 1.0F};
            e.colors["TableBorderLight"] = ImVec4{0.149F, 0.169F, 0.216F, 0.5F};
            return e;
        }

        /** @brief Constructs the unchanged Light built-in palette without publishing it. */
        ThemeEntry MakeLightTheme() {
            ThemeEntry e;
            e.name = "Light";
            e.isBuiltIn = true;
            e.colors["WindowBg"] = ImVec4{0.941F, 0.937F, 0.929F, 1.0F};
            e.colors["ChildBg"] = ImVec4{0.961F, 0.957F, 0.953F, 1.0F};
            e.colors["PopupBg"] = ImVec4{0.961F, 0.957F, 0.953F, 1.0F};
            e.colors["FrameBg"] = ImVec4{0.902F, 0.898F, 0.890F, 1.0F};
            e.colors["FrameBgHovered"] = ImVec4{0.867F, 0.863F, 0.855F, 1.0F};
            e.colors["FrameBgActive"] = ImVec4{0.867F, 0.863F, 0.855F, 1.0F};
            e.colors["Button"] = ImVec4{0.902F, 0.898F, 0.890F, 1.0F};
            e.colors["ButtonHovered"] = ImVec4{0.016F, 0.647F, 0.988F, 0.12F};
            e.colors["ButtonActive"] = ImVec4{0.016F, 0.647F, 0.988F, 0.22F};
            e.colors["Text"] = ImVec4{0.125F, 0.129F, 0.137F, 1.0F};
            e.colors["TextDisabled"] = ImVec4{0.529F, 0.525F, 0.518F, 1.0F};
            e.colors["Border"] = ImVec4{0.784F, 0.780F, 0.773F, 1.0F};
            e.colors["ScrollbarGrab"] = ImVec4{0.659F, 0.655F, 0.647F, 1.0F};
            e.colors["ScrollbarGrabHovered"] = ImVec4{0.529F, 0.525F, 0.518F, 1.0F};
            e.colors["ScrollbarGrabActive"] = ImVec4{0.125F, 0.129F, 0.137F, 1.0F};
            e.colors["CheckMark"] = ImVec4{0.016F, 0.647F, 0.988F, 1.0F};
            e.colors["SliderGrab"] = ImVec4{0.016F, 0.647F, 0.988F, 1.0F};
            e.colors["SliderGrabActive"] = ImVec4{0.149F, 0.714F, 0.992F, 1.0F};
            e.colors["Header"] = ImVec4{0.016F, 0.647F, 0.988F, 0.12F};
            e.colors["HeaderHovered"] = ImVec4{0.867F, 0.863F, 0.855F, 1.0F};
            e.colors["HeaderActive"] = ImVec4{0.016F, 0.647F, 0.988F, 0.18F};
            e.colors["ResizeGrip"] = ImVec4{0.016F, 0.647F, 0.988F, 0.25F};
            e.colors["ResizeGripHovered"] = ImVec4{0.016F, 0.647F, 0.988F, 0.67F};
            e.colors["ResizeGripActive"] = ImVec4{0.016F, 0.647F, 0.988F, 1.0F};
            e.colors["PlotLines"] = ImVec4{0.016F, 0.647F, 0.988F, 1.0F};
            e.colors["PlotHistogram"] = ImVec4{0.016F, 0.647F, 0.988F, 1.0F};
            e.colors["TableBorderStrong"] = ImVec4{0.784F, 0.780F, 0.773F, 1.0F};
            e.colors["TableBorderLight"] = ImVec4{0.784F, 0.780F, 0.773F, 0.5F};
            return e;
        }
    }  // namespace

    /** @copydoc RefreshThemeList */
    void RefreshThemeList(const char *additionalPath, const char *userThemesPath) {
        ThemeList().clear();

        // Built-in themes
        {
            ThemeEntry e;
            e.name = "Horo Dark";
            e.isBuiltIn = true;
            ThemeList().push_back(std::move(e));
        }
        ThemeList().push_back(MakeMidnightTheme());
        ThemeList().push_back(MakeLightTheme());

        AppendCustomThemes(additionalPath, userThemesPath);
    }

    /** @copydoc LoadThemeFromJson */
    bool LoadThemeFromJson(const char *path, ThemeEntry &outEntry) {
        if (path == nullptr)
            return false;
        const auto nativePath = std::filesystem::u8path(path);
        std::ifstream file(nativePath, std::ios::binary);  // NOSONAR(cpp:S2083)
        if (!file.is_open())
            return false;

        constexpr std::size_t maximumThemeBytes = 256U * 1024U;
        std::string text(maximumThemeBytes + 1U, '\0');
        file.read(text.data(), static_cast<std::streamsize>(text.size()));
        const auto size = static_cast<std::size_t>(file.gcount());
        if (file.bad() || size > maximumThemeBytes)
            return false;
        text.resize(size);
        try {
            Foundation::JsonParseGuard guard{16};
            if (!guard.Validate(text.begin(), text.end(), true))
                return false;
            const nlohmann::json document = nlohmann::json::parse(text, nullptr, false, true);
            if (document.is_discarded() || !document.is_object())
                return false;

            ThemeEntry loaded;
            const auto nameIt = document.find("name");
            const auto encodedName = nativePath.stem().u8string();
            loaded.name = nameIt != document.end() && nameIt->is_string() ? nameIt->get<std::string>()
                                                                          : std::string{encodedName.begin(), encodedName.end()};
            const auto encodedSource = nativePath.generic_u8string();
            loaded.sourcePath.assign(encodedSource.begin(), encodedSource.end());
            loaded.isBuiltIn = false;
            loaded.designTokens = DefaultDesignTokens();
            ReadThemeColors(document, loaded.colors);
            ReadDesignTokenOverrides(document, loaded.designTokens);
            if (const auto tokensIt = document.find("tokens");
                loaded.colors.empty() && (tokensIt == document.end() || !tokensIt->is_object()))
                return false;
            outEntry = std::move(loaded);
            return true;
        } catch (const nlohmann::json::exception &) {
            return false;
        }
    }

    /** @copydoc ScopedFontScale::ScopedFontScale */
    ScopedFontScale::ScopedFontScale(const float scale) : previous_(ImGui::GetCurrentWindowRead()->FontWindowScale) {
        ImGui::SetWindowFontScale(scale);
    }

    /** @copydoc ScopedFontScale::~ScopedFontScale */
    ScopedFontScale::~ScopedFontScale() {
        ImGui::SetWindowFontScale(previous_);
    }

    /** @copydoc ScopedTextStyle::NativeFontPixels */
    float ScopedTextStyle::NativeFontPixels(const float fallback) noexcept {
        const auto *current = ImGui::GetFont();
        const float pixels = current ? current->FontSize * current->Scale : fallback;
        const auto *parent = ImGui::GetCurrentWindowRead()->ParentWindow;
        const float parentScale = parent ? parent->FontWindowScale : 1.0F;
        return pixels * ImGui::GetIO().FontGlobalScale * parentScale;
    }

    /** @copydoc SetUiScalePercent */
    void SetUiScalePercent(const int percent) {
        ApplyUiScale(percent, 1.0F);
    }

    /** @copydoc ApplyUiScale(int, float) */
    void ApplyUiScale(const int percent, const float displayToWindowScale) noexcept {
        ApplyUiScale(percent, displayToWindowScale, 1.0F);
    }

    /** @copydoc ApplyUiScale(int, float, float) */
    void ApplyUiScale(const int percent, const float displayToWindowScale, const float accessibilityScale) noexcept {
        if (!std::isfinite(displayToWindowScale) || displayToWindowScale <= 0.0F ||
            !(accessibilityScale >= 0.5F && accessibilityScale <= 3.0F))
            return;
        const float userScale = static_cast<float>(std::clamp(percent, 75, 200)) / 100.0F;
        auto &state = VisualState();
        const float scale = std::clamp(userScale * displayToWindowScale * accessibilityScale, 0.5F, 3.0F);
        if (state.layoutScale == scale && state.layoutBase) {
            ApplyNativeFontScale(state.tokens.sizes.uiScale);
            return;
        }
        state.layoutScale = scale;
        ResolveActiveTokens();
        if (state.context)
            ApplyNativeLayout(ImGui::GetStyle());
    }

    namespace {
        /** @brief Captures the native style's semantic colours for an authored custom theme. */
        DesignTokens CustomThemeTokens(const ThemeEntry &entry, const ImGuiStyle &style) {
            DesignTokens tokens = entry.designTokens;
            const auto &c = style.Colors;
            tokens.colors.surfaceRoot = c[ImGuiCol_WindowBg];
            tokens.colors.surfaceWindow = c[ImGuiCol_ChildBg];
            tokens.colors.surfacePanel = c[ImGuiCol_PopupBg];
            tokens.colors.surfaceRaised = c[ImGuiCol_FrameBg];
            tokens.colors.surfaceHover = c[ImGuiCol_FrameBgHovered];
            tokens.colors.border = c[ImGuiCol_Border];
            tokens.colors.borderStrong = c[ImGuiCol_TableBorderStrong];
            tokens.colors.textPrimary = c[ImGuiCol_Text];
            tokens.colors.textMuted = c[ImGuiCol_TextDisabled];
            tokens.colors.textDim = c[ImGuiCol_TextDisabled];
            tokens.colors.actionPrimary = c[ImGuiCol_CheckMark];
            tokens.colors.actionPrimaryHover = c[ImGuiCol_SliderGrabActive];
            tokens.colors.actionPrimaryActive = c[ImGuiCol_SliderGrabActive];
            tokens.colors.actionPrimarySoft = c[ImGuiCol_Header];
            tokens.colors.textOnActionPrimary = c[ImGuiCol_WindowBg];
            return tokens;
        }

        /** @brief Installs the built-in preset and uses its native colours only when the entry has no overrides. */
        void InstallBuiltInTheme(int index, bool useNativeDefaults, ImGuiStyle &style) {
            switch (index) {
                case 0:
                    if (useNativeDefaults)
                        ApplyHoroDark(style);
                    InstallUnscaledTokens(DefaultDesignTokens());
                    break;
                case 1:
                    if (useNativeDefaults)
                        ApplyMidnight(style);
                    ApplyMidnightDesignTokens();
                    break;
                case 2:
                    if (useNativeDefaults)
                        ApplyLight(style);
                    ApplyLightDesignTokens();
                    break;
                default:
                    InstallUnscaledTokens(DefaultDesignTokens());
                    break;
            }
        }
    }  // namespace

    /** @copydoc SelectThemeByIndex */
    void SelectThemeByIndex(const int index) {
        if (index < 0 || static_cast<std::size_t>(index) >= ThemeList().size())
            return;

        auto &style = ImGui::GetStyle();
        RestoreNativePalette(style);
        ActiveThemeIndex() = index;
        const auto &entry = ThemeList()[index];
        if (!entry.colors.empty())
            ApplyColorsToStyle(entry.colors, style);
        if (entry.isBuiltIn) {
            InstallBuiltInTheme(index, entry.colors.empty(), style);
        } else if (entry.colors.empty()) {
            // Token-only presets inherit the packaged palette, independent of the last preview or reload.
            ApplyHoroDark(style);
            InstallUnscaledTokens(entry.designTokens);
        } else {
            InstallUnscaledTokens(CustomThemeTokens(entry, style));
        }

        ApplyNativeLayout(style);
        ApplyNativeContrast(style);
    }

    /** @copydoc ApplyVisualPreferences */
    void ApplyVisualPreferences(const VisualPreferences preferences) noexcept {
        auto &state = VisualState();
        if (state.preferences == preferences)
            return;
        auto &style = ImGui::GetStyle();
        RestoreNativePalette(style);
        state.preferences = preferences;
        ResolveActiveTokens();
        ApplyNativeContrast(style);
    }

    /** @copydoc GetVisualPreferences */
    VisualPreferences GetVisualPreferences() noexcept {
        return VisualState().preferences;
    }

    int GetActiveThemeIndex() {
        return ActiveThemeIndex();
    }

    /** @copydoc ApplyReloadedTheme */
    bool ApplyReloadedTheme(ThemeEntry candidate) {
        const int index = GetActiveThemeIndex();
        if (index < 0 || static_cast<std::size_t>(index) >= ThemeList().size() || candidate.isBuiltIn)
            return false;
        const auto &current = ThemeList()[static_cast<std::size_t>(index)];
        if (current.isBuiltIn || current.sourcePath != candidate.sourcePath)
            return false;
        candidate.id = current.id;
        ThemeList()[static_cast<std::size_t>(index)] = std::move(candidate);
        SelectThemeByIndex(index);
        return true;
    }

    // ── Legacy preset API (for backward compat) ──────────────────────────

    namespace {
        void ApplyHoroDark(ImGuiStyle &style) {
            auto *c = style.Colors;
            c[ImGuiCol_WindowBg] = {0.039F, 0.047F, 0.059F, 1.0F};
            c[ImGuiCol_ChildBg] = {0.071F, 0.082F, 0.102F, 1.0F};
            c[ImGuiCol_PopupBg] = {0.071F, 0.082F, 0.102F, 1.0F};
            c[ImGuiCol_FrameBg] = {0.122F, 0.141F, 0.169F, 1.0F};
            c[ImGuiCol_FrameBgHovered] = {0.137F, 0.157F, 0.188F, 1.0F};
            c[ImGuiCol_FrameBgActive] = {0.137F, 0.157F, 0.188F, 1.0F};
            c[ImGuiCol_Button] = {0.122F, 0.141F, 0.169F, 1.0F};
            c[ImGuiCol_ButtonHovered] = {0.016F, 0.647F, 0.988F, 0.14F};
            c[ImGuiCol_ButtonActive] = {0.016F, 0.647F, 0.988F, 0.24F};
            c[ImGuiCol_Text] = {0.910F, 0.894F, 0.851F, 1.0F};
            c[ImGuiCol_TextDisabled] = {0.369F, 0.357F, 0.329F, 1.0F};
            c[ImGuiCol_Border] = {0.165F, 0.184F, 0.216F, 1.0F};
            c[ImGuiCol_BorderShadow] = {0.0F, 0.0F, 0.0F, 0.0F};
            c[ImGuiCol_ScrollbarBg] = {0.0F, 0.0F, 0.0F, 0.0F};
            c[ImGuiCol_ScrollbarGrab] = {0.227F, 0.251F, 0.286F, 1.0F};
            c[ImGuiCol_ScrollbarGrabHovered] = {0.369F, 0.357F, 0.329F, 1.0F};
            c[ImGuiCol_ScrollbarGrabActive] = {0.910F, 0.894F, 0.851F, 1.0F};
            c[ImGuiCol_CheckMark] = {0.016F, 0.647F, 0.988F, 1.0F};
            c[ImGuiCol_SliderGrab] = {0.016F, 0.647F, 0.988F, 1.0F};
            c[ImGuiCol_SliderGrabActive] = {0.149F, 0.714F, 0.992F, 1.0F};
            c[ImGuiCol_Header] = {0.016F, 0.647F, 0.988F, 0.14F};
            c[ImGuiCol_HeaderHovered] = {0.137F, 0.157F, 0.188F, 1.0F};
            c[ImGuiCol_HeaderActive] = {0.137F, 0.157F, 0.188F, 1.0F};
            c[ImGuiCol_ResizeGrip] = {0.016F, 0.647F, 0.988F, 0.25F};
            c[ImGuiCol_ResizeGripHovered] = {0.016F, 0.647F, 0.988F, 0.67F};
            c[ImGuiCol_ResizeGripActive] = {0.016F, 0.647F, 0.988F, 1.0F};
            c[ImGuiCol_PlotLines] = {0.016F, 0.647F, 0.988F, 1.0F};
            c[ImGuiCol_PlotHistogram] = {0.016F, 0.647F, 0.988F, 1.0F};
            c[ImGuiCol_TableBorderStrong] = {0.165F, 0.184F, 0.216F, 1.0F};
            c[ImGuiCol_TableBorderLight] = {0.165F, 0.184F, 0.216F, 0.5F};
        }

        void ApplyMidnight(ImGuiStyle &style) {
            auto *c = style.Colors;
            c[ImGuiCol_WindowBg] = {0.027F, 0.039F, 0.063F, 1.0F};
            c[ImGuiCol_ChildBg] = {0.047F, 0.063F, 0.094F, 1.0F};
            c[ImGuiCol_PopupBg] = {0.047F, 0.063F, 0.094F, 1.0F};
            c[ImGuiCol_FrameBg] = {0.086F, 0.106F, 0.149F, 1.0F};
            c[ImGuiCol_FrameBgHovered] = {0.106F, 0.125F, 0.173F, 1.0F};
            c[ImGuiCol_FrameBgActive] = {0.106F, 0.125F, 0.173F, 1.0F};
            c[ImGuiCol_Button] = {0.086F, 0.106F, 0.149F, 1.0F};
            c[ImGuiCol_ButtonHovered] = {0.447F, 0.282F, 0.847F, 0.18F};
            c[ImGuiCol_ButtonActive] = {0.447F, 0.282F, 0.847F, 0.28F};
            c[ImGuiCol_Text] = {0.867F, 0.855F, 0.898F, 1.0F};
            c[ImGuiCol_TextDisabled] = {0.361F, 0.349F, 0.400F, 1.0F};
            c[ImGuiCol_Border] = {0.149F, 0.169F, 0.216F, 1.0F};
            c[ImGuiCol_BorderShadow] = {0.0F, 0.0F, 0.0F, 0.0F};
            c[ImGuiCol_ScrollbarBg] = {0.0F, 0.0F, 0.0F, 0.0F};
            c[ImGuiCol_ScrollbarGrab] = {0.212F, 0.231F, 0.278F, 1.0F};
            c[ImGuiCol_ScrollbarGrabHovered] = {0.361F, 0.349F, 0.400F, 1.0F};
            c[ImGuiCol_ScrollbarGrabActive] = {0.867F, 0.855F, 0.898F, 1.0F};
            c[ImGuiCol_CheckMark] = {0.447F, 0.282F, 0.847F, 1.0F};
            c[ImGuiCol_SliderGrab] = {0.447F, 0.282F, 0.847F, 1.0F};
            c[ImGuiCol_SliderGrabActive] = {0.545F, 0.400F, 0.902F, 1.0F};
            c[ImGuiCol_Header] = {0.447F, 0.282F, 0.847F, 0.18F};
            c[ImGuiCol_HeaderHovered] = {0.106F, 0.125F, 0.173F, 1.0F};
            c[ImGuiCol_HeaderActive] = {0.106F, 0.125F, 0.173F, 1.0F};
            c[ImGuiCol_ResizeGrip] = {0.447F, 0.282F, 0.847F, 0.25F};
            c[ImGuiCol_ResizeGripHovered] = {0.447F, 0.282F, 0.847F, 0.67F};
            c[ImGuiCol_ResizeGripActive] = {0.447F, 0.282F, 0.847F, 1.0F};
            c[ImGuiCol_PlotLines] = {0.447F, 0.282F, 0.847F, 1.0F};
            c[ImGuiCol_PlotHistogram] = {0.447F, 0.282F, 0.847F, 1.0F};
            c[ImGuiCol_TableBorderStrong] = {0.149F, 0.169F, 0.216F, 1.0F};
            c[ImGuiCol_TableBorderLight] = {0.149F, 0.169F, 0.216F, 0.5F};
        }

        void ApplyLight(ImGuiStyle &style) {
            auto *c = style.Colors;
            c[ImGuiCol_WindowBg] = {0.941F, 0.937F, 0.929F, 1.0F};
            c[ImGuiCol_ChildBg] = {0.961F, 0.957F, 0.953F, 1.0F};
            c[ImGuiCol_PopupBg] = {0.961F, 0.957F, 0.953F, 1.0F};
            c[ImGuiCol_FrameBg] = {0.902F, 0.898F, 0.890F, 1.0F};
            c[ImGuiCol_FrameBgHovered] = {0.867F, 0.863F, 0.855F, 1.0F};
            c[ImGuiCol_FrameBgActive] = {0.867F, 0.863F, 0.855F, 1.0F};
            c[ImGuiCol_Button] = {0.902F, 0.898F, 0.890F, 1.0F};
            c[ImGuiCol_ButtonHovered] = {0.016F, 0.647F, 0.988F, 0.12F};
            c[ImGuiCol_ButtonActive] = {0.016F, 0.647F, 0.988F, 0.22F};
            c[ImGuiCol_Text] = {0.125F, 0.129F, 0.137F, 1.0F};
            c[ImGuiCol_TextDisabled] = {0.529F, 0.525F, 0.518F, 1.0F};
            c[ImGuiCol_Border] = {0.784F, 0.780F, 0.773F, 1.0F};
            c[ImGuiCol_BorderShadow] = {0.0F, 0.0F, 0.0F, 0.0F};
            c[ImGuiCol_ScrollbarBg] = {0.0F, 0.0F, 0.0F, 0.0F};
            c[ImGuiCol_ScrollbarGrab] = {0.659F, 0.655F, 0.647F, 1.0F};
            c[ImGuiCol_ScrollbarGrabHovered] = {0.529F, 0.525F, 0.518F, 1.0F};
            c[ImGuiCol_ScrollbarGrabActive] = {0.125F, 0.129F, 0.137F, 1.0F};
            c[ImGuiCol_CheckMark] = {0.016F, 0.647F, 0.988F, 1.0F};
            c[ImGuiCol_SliderGrab] = {0.016F, 0.647F, 0.988F, 1.0F};
            c[ImGuiCol_SliderGrabActive] = {0.149F, 0.714F, 0.992F, 1.0F};
            c[ImGuiCol_Header] = {0.016F, 0.647F, 0.988F, 0.12F};
            c[ImGuiCol_HeaderHovered] = {0.867F, 0.863F, 0.855F, 1.0F};
            c[ImGuiCol_HeaderActive] = {0.867F, 0.863F, 0.855F, 1.0F};
            c[ImGuiCol_ResizeGrip] = {0.016F, 0.647F, 0.988F, 0.25F};
            c[ImGuiCol_ResizeGripHovered] = {0.016F, 0.647F, 0.988F, 0.67F};
            c[ImGuiCol_ResizeGripActive] = {0.016F, 0.647F, 0.988F, 1.0F};
            c[ImGuiCol_PlotLines] = {0.016F, 0.647F, 0.988F, 1.0F};
            c[ImGuiCol_PlotHistogram] = {0.016F, 0.647F, 0.988F, 1.0F};
            c[ImGuiCol_TableBorderStrong] = {0.784F, 0.780F, 0.773F, 1.0F};
            c[ImGuiCol_TableBorderLight] = {0.784F, 0.780F, 0.773F, 0.5F};
        }

        Preset &CurrentPreset() {
            return VisualState().preset;
        }
    }  // namespace

    /** @copydoc Apply */
    void Apply(ImGuiStyle &style, const char *overridePath, const char *userThemesPath) {
        if (const auto &layout = VisualState().layoutBase)
            CopyNativeMetrics(style, *layout);
        auto &state = VisualState();
        state.preferences = {};
        state.nativeBase.reset();
        state.layoutBase.reset();
        state.layoutScale = 1.0F;
        ImGui::StyleColorsDark();
        style.WindowRounding = 0;
        style.FrameRounding = Layout::Radius;
        style.ChildRounding = Layout::Radius;
        style.PopupRounding = Layout::Radius;
        style.ScrollbarRounding = Layout::Radius;
        style.GrabRounding = Layout::Radius;
        style.WindowBorderSize = 0;
        style.FrameBorderSize = 1;
        style.ChildBorderSize = 1;
        style.WindowPadding = ImVec2{0, 0};
        style.FramePadding = ImVec2{10, 7};
        style.ItemSpacing = ImVec2{8, 8};
        style.ItemInnerSpacing = ImVec2{8, 4};
        style.ScrollbarSize = 10.0F;

        RefreshThemeList(overridePath, userThemesPath);

        bool selectedOverride = false;
        if (overridePath && overridePath[0] != '\0') {
            std::error_code ec;
            if (std::filesystem::is_regular_file(std::filesystem::u8path(overridePath), ec)) {
                ThemeEntry theme;
                if (LoadThemeFromJson(overridePath, theme)) {
                    ThemeList().push_back(std::move(theme));
                    SelectThemeByIndex(static_cast<int>(GetThemeList().size()) - 1);
                    selectedOverride = true;
                }
            }
        }
        if (!selectedOverride)
            SelectThemeByIndex(0);
    }

    void SetThemePreset(const Preset preset) {
        CurrentPreset() = preset;
    }

    Preset GetThemePreset() {
        return CurrentPreset();
    }

    void ApplyCurrentTheme() {
        RestoreNativePalette(ImGui::GetStyle());
        switch (CurrentPreset()) {
            case Preset::Midnight:
                ApplyMidnight(ImGui::GetStyle());
                ApplyMidnightDesignTokens();
                break;
            case Preset::Light:
                ApplyLight(ImGui::GetStyle());
                ApplyLightDesignTokens();
                break;
            default:
                ApplyHoroDark(ImGui::GetStyle());
                InstallUnscaledTokens(DefaultDesignTokens());
                break;
        }
        ApplyNativeLayout(ImGui::GetStyle());
        ApplyNativeContrast(ImGui::GetStyle());
    }
}  // namespace Horo::Editor::Theme
