#include "GamePanelView.h"

#include "Horo/Editor/EditorUiComponents.h"

#include <algorithm>
#include <cmath>
#include <imgui.h>

namespace Horo::Editor {
    namespace {
        /** @brief Draws the paused Play shortcut when the workspace has an Input Mapping route. */
        bool DrawPausedInputMapping(const GamePanelFrame &frame, const GameInspectionDrawContext &context) {
            return frame.state == EditorPlayState::Paused && frame.inputMappingLabel &&
                   Ui::Button({.label = frame.inputMappingLabel->c_str(),
                               .variant = Ui::ButtonVariant::Secondary,
                               .font = context.fonts.sans,
                               .componentSize = Ui::ComponentSize::Small});
        }

        /** @brief Draws the overlays in interaction order using the workspace's Decision command availability. */
        GamePanelResult DrawPlayOverlays(const GamePanelFrame &frame, GameAgentInspection &agentInspection,
                                         const GameInspectionDrawContext &context) {
            if (frame.source != EditorPlayViewSource::AuthoredCamera) {
                const auto key = frame.source == EditorPlayViewSource::Simulator ? "simulator_preview" : "xr_mirror";
                ImGui::TextWrapped("%s", kGameTextScope.Text(context.localization, key).c_str());
            }

            GamePanelResult result;
            if (DrawPausedInputMapping(frame, context))
                result.action = GameOpenInputMapping{};
            if (frame.decisionProblem) {
                const auto choice =
                    DrawGameDecisionProblem(*frame.decisionProblem,
                                            frame.canRequestDecisionAction && std::holds_alternative<std::monostate>(result.action),
                                            context);
                if (choice != GameDecisionProblemAction::None)
                    result.action = choice;
            }

            if (frame.aiPolicy && (frame.state == EditorPlayState::Playing || frame.state == EditorPlayState::Paused))
                DrawGameAiPolicy(*frame.aiPolicy, context);

            const auto inspection =
                agentInspection.Draw(frame.agentHistory, frame.debug,
                                     frame.canRequestDecisionAction && std::holds_alternative<std::monostate>(result.action), context,
                                     frame.decisionReload);
            result.visibleAgent = inspection.visibleAgent;
            if (inspection.action)
                result.action = *inspection.action;
            else if (inspection.reload)
                result.action = *inspection.reload;
            return result;
        }

        /** @brief Draws the current Play error or centered placeholder inside the viewport area. */
        void DrawUnavailable(const ImVec2 &origin, const ImVec2 &size, const GamePanelFrame &frame,
                             const GameInspectionDrawContext &context) {
            const float available = std::min(size.x, ImGui::GetContentRegionAvail().x);
            if (available <= 1.0F || size.y <= 0.0F)
                return;
            const auto fallback = GameViewportPlaceholder(frame.source);
            const std::string_view message =
                frame.playError.empty() ? kGameTextScope.Text(context.localization, fallback) : frame.playError;
            const auto extent = [&] {
                Theme::ScopedTextStyle text{context.fonts.sans, Theme::TextPx::Body(), Theme::FontPx::Sans};
                const float wrap = std::max(1.0F, std::floor(available) - 1.0F);
                return ImGui::CalcTextSize(message.data(), message.data() + message.size(), false, wrap);
            }();
            // Preserve the measured line breaks after the shared control reserves its wrap margin.
            const float width = std::min(available, extent.x + 2.0F);
            ImGui::SetCursorScreenPos(ImVec2(origin.x + (available - width) * 0.5F, origin.y + std::max(0.0F, (size.y - extent.y) * 0.5F)));
            Ui::WrappedText(width, message, Theme::Text(), context.fonts);
        }

        /** @brief Publishes the area left by the overlays and draws the admitted logical viewport binding. */
        void DrawViewport(const float width, const GamePanelFrame &frame, GamePanelViewport *viewport,
                          const GameInspectionDrawContext &context) {
            const auto origin = ImGui::GetCursorScreenPos();
            const ImVec2 size{width, std::max(0.0F, ImGui::GetContentRegionAvail().y)};
            if (viewport) {
                const auto scale = ImGui::GetIO().DisplayFramebufferScale;
                const auto image = viewport->RequestImage(RequestGameViewportPixels(size.x, size.y, scale.x, scale.y));
                const auto route = ResolveGameViewportImage({.state = frame.state,
                                                             .source = frame.source,
                                                             .simulatorAvailable = frame.simulatorAvailable,
                                                             .hasRenderer = true,
                                                             .hasTexture = image.textureId != 0});
                if (route == GameViewportImageRoute::SelectedXr ||
                    (route == GameViewportImageRoute::NeedsReadyRenderer && viewport->IsReady())) {
                    auto &draw = *ImGui::GetWindowDrawList();
                    const ImVec2 end{origin.x + size.x, origin.y + size.y};
                    draw.AddImage(static_cast<ImTextureID>(image.textureId), origin, end, ImVec2(image.u0, image.v0),
                                  ImVec2(image.u1, image.v1));
                    if (frame.captions.preview && frame.captions.draw) {
                        draw.PushClipRect(origin, end, true);
                        frame.captions.draw(draw, origin, size, context.fonts, *frame.captions.preview);
                        draw.PopClipRect();
                    }
                    return;
                }
            }
            DrawUnavailable(origin, size, frame, context);
        }
    }  // namespace

    /** @copydoc DrawGamePanel */
    GamePanelResult DrawGamePanel(const ImVec2 &size, const GamePanelFrame &frame, GamePanelViewport *viewport,
                                  GameAgentInspection &agentInspection, const GameInspectionDrawContext &context) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        const bool visible =
            ImGui::BeginChild("##GameContent", size, false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);
        GamePanelResult result;
        if (visible) {
            result = DrawPlayOverlays(frame, agentInspection, context);
            DrawViewport(size.x, frame, viewport, context);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        return result;
    }
}  // namespace Horo::Editor
