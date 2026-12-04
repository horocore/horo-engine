#include "WorkspaceToolbar.h"

#include "Horo/Editor/EditorIcons.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

#include <algorithm>
#include <imgui_internal.h>

namespace Horo::Editor {
    namespace {
        /** @brief Presents cached project identity without overlapping the transport controls. */
        void DrawProjectIdentity(const std::string &name, const Theme::Fonts &fonts) {
            if (name.empty())
                return;
            const float gap = Ui::ScaledLayoutValue(8);
            const float iconSize = Ui::ScaledLayoutValue(20);
            const float available = ImGui::GetWindowWidth() - ImGui::GetCursorPosX() - Ui::ScaledLayoutValue(140);
            const float width = std::min(ImGui::GetWindowWidth() * 0.25F, available);
            if (width < iconSize + gap)
                return;
            ImGui::SetCursorPosY(0);
            const ImVec2 start = ImGui::GetCursorScreenPos();
            const float height = ImGui::GetWindowHeight();
            ImGui::Dummy({width, height});
            auto *drawList = ImGui::GetWindowDrawList();
            Ui::DrawEditorIcon(drawList, Ui::UiIcon::Folder, {start.x, start.y + (height - iconSize) * 0.5F}, {iconSize, iconSize},
                               Theme::U32(Theme::Accent()));
            const float y = start.y + (height - ImGui::GetTextLineHeight()) * 0.5F;
            ImGui::RenderTextEllipsis(drawList, {start.x + iconSize + gap, y}, {start.x + width, y + ImGui::GetTextLineHeight()},
                                      start.x + width, start.x + width, name.c_str(), nullptr, nullptr);
            if (ImGui::IsItemHovered())
                Ui::ShowTooltip(name.c_str(), &fonts);
            ImGui::SameLine(0, gap);
        }

        /** @brief Draws the separately aligned profile action when its localized label can fit. */
        bool DrawProfiles(float availableRight, float minimumX, bool enabled, const ILocalizationService &localization,
                          const Theme::Fonts &fonts) {
            const auto &label = localization.Get("editor", "workspace.play_topology.button");
            const auto metrics = DesignSystem::MetricsFor(Theme::GetActiveTokens(), Ui::ComponentSize::Small);
            float width{};
            {
                Theme::ScopedTextStyle text(fonts.sans, metrics.fontSize, Theme::FontPx::Sans);
                width = ImGui::CalcTextSize(label.c_str()).x + metrics.paddingX * 2;
            }
            const float x = availableRight - width;
            if (x < minimumX)
                return false;
            ImGui::SetCursorPos({x, (ImGui::GetWindowHeight() - Ui::ScaledLayoutValue(28)) * 0.5F});
            const auto stableLabel = label + "###workspace_play_profiles";
            return Ui::Button({.label = stableLabel.c_str(),
                               .size = {0, 28},
                               .variant = Ui::ButtonVariant::Secondary,
                               .enabled = enabled,
                               .font = fonts.sans,
                               .componentSize = Ui::ComponentSize::Small});
        }

        /** @brief Draws stable transport slots from the canonical Play lifecycle. */
        WorkspaceToolbarAction DrawTransport(float availableRight, const WorkspaceToolbarFrame &frame,
                                             const ILocalizationService &localization, const Theme::Fonts &fonts) {
            using enum WorkspaceToolbarAction;
            const bool idle = frame.playState == EditorPlayState::Idle || frame.playState == EditorPlayState::Failed;
            const bool paused = frame.playState == EditorPlayState::Paused;
            const bool playing = frame.playState == EditorPlayState::Playing;
            const bool interactive = frame.hasProject && (idle || paused || playing);
            const float gap = Ui::ScaledLayoutValue(4);
            const float controlSize = Ui::ScaledLayoutValue(32);
            const float transportWidth = controlSize * 3 + gap * 2;
            const float firstAvailable = ImGui::GetCursorPosX() + gap;
            if (availableRight - firstAvailable < transportWidth)
                return None;
            const float centeredX = (ImGui::GetWindowWidth() - transportWidth) * 0.5F;
            const float x = std::clamp(centeredX, firstAvailable, availableRight - transportWidth);
            const float controlY = (ImGui::GetWindowHeight() - controlSize) * 0.5F;
            ImGui::SetCursorPos({x, controlY});
            auto result = None;
            const auto draw = [&](const char *id, Ui::IconButtonGlyph icon, const char *tooltipKey, bool enabled, bool selected,
                                  WorkspaceToolbarAction action) {
                ImGui::SetCursorPosY(controlY);
                const auto &tooltip = localization.Get("editor", tooltipKey);
                if (Ui::IconButton({.id = id,
                                    .glyph = icon,
                                    .size = {32, 32},
                                    .tooltip = tooltip.c_str(),
                                    .enabled = enabled,
                                    .componentSize = Ui::ComponentSize::Small,
                                    .borderless = true,
                                    .selected = selected}))
                    result = action;
            };
            draw("workspace_play_toggle", idle ? Ui::IconButtonGlyph::Play : Ui::IconButtonGlyph::Stop,
                 idle ? "web_workspace.toolbar.play" : "workspace.play.stop", interactive, !idle, idle ? Start : Stop);
            ImGui::SameLine(0, gap);
            draw("workspace_play_pause", paused ? Ui::IconButtonGlyph::Play : Ui::IconButtonGlyph::Pause,
                 paused ? "workspace.play.resume" : "workspace.play.pause", interactive && (playing || paused), paused,
                 paused ? Resume : Pause);
            ImGui::SameLine(0, gap);
            draw("workspace_play_step", Ui::IconButtonGlyph::Step, "workspace.play.step", interactive && paused, false, Step);
            return DrawProfiles(availableRight, x + transportWidth + gap * 3, idle, localization, fonts) ? OpenProfiles : result;
        }
    }  // namespace

    /** @copydoc DrawWorkspaceProjectToolbar */
    WorkspaceToolbarAction DrawWorkspaceProjectToolbar(const ImVec2 &position, const ImVec2 &size, const WorkspaceToolbarFrame &frame,
                                                        const ILocalizationService &localization, const Theme::Fonts &fonts) {
        const float padding = Ui::ScaledLayoutValue(12);
        ImGui::SetNextWindowPos(position);
        ImGui::SetNextWindowSize(size);
        ImGui::SetNextWindowContentSize({std::max(0.0F, size.x - padding * 2.0F), size.y});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::Bg0());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {padding, 0.0F});
        ImGui::Begin("##WorkspaceToolbar", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoSavedSettings);
        WorkspaceToolbarAction action;
        {
            const Theme::ScopedTextStyle text(fonts.sans, Theme::TextPx::Label(), Theme::FontPx::Sans);
            DrawProjectIdentity(frame.projectName, fonts);
            action = DrawTransport(size.x - padding, frame, localization, fonts);
        }
        ImGui::GetWindowDrawList()->AddLine({position.x, position.y + size.y - 1.0F}, {position.x + size.x, position.y + size.y - 1.0F},
                                            Theme::U32(Theme::Border()));
        ImGui::End();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor();
        return action;
    }
}  // namespace Horo::Editor
