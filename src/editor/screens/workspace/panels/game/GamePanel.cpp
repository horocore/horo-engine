#include "editor/screens/workspace/panels/game/GamePanel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"

#include "GameViewportPresentation.h"

#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "editor/renderer/EditorViewportRenderer.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/panels/input_mapping/InputMappingPanel.h"

#include <algorithm>
#include <format>

namespace Horo::Editor {
    namespace {
        /** @brief Selects a localized label for the typed runtime phase. */
        std::string_view DecisionProblemPhaseText(EditorPlayDecisionPhase phase) {
            switch (phase) {
                case EditorPlayDecisionPhase::TaskProvider:
                    return "ai_problem_provider";
                case EditorPlayDecisionPhase::Commit:
                    return "ai_problem_commit";
                case EditorPlayDecisionPhase::Evaluate:
                    return "ai_problem_evaluate";
            }
            return "ai_problem_evaluate";
        }

        /** @brief Displays an owner-correlated runtime diagnostic and emits a typed selection intent. */
        void DrawDecisionProblem(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &command,
                                 const EditorGuiContext &context) {
            const auto &problem = viewModel.playDecisionProblem;
            if (!problem)
                return;
            const auto text = [&](std::string_view key) -> const std::string & {
                return GamePanel::kTextScope.Text(context.localization, key);
            };
            const auto &fonts = context.theme.fonts;
            const auto color = problem->error.severity >= ErrorSeverity::Error ? Theme::Err() : Theme::Warn();
            const auto &phase = text(DecisionProblemPhaseText(problem->phase));
            Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                            std::format("{} · {} · {} {} · {} · {}", text("ai_problem"), phase, text("ai_problem_tick"), problem->tick,
                                        problem->error.code.Value(), problem->error.message),
                            color, fonts);
            if (problem->graph.IsValid() && problem->node.IsValid()) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                                std::format("{} {} · {} {}", text("ai_problem_graph"), problem->graph.Value(), text("ai_problem_node"),
                                            problem->node.Value()),
                                Theme::Muted(), fonts);
                if (Ui::Button({.label = text("ai_problem_open_graph").c_str(),
                                .variant = Ui::ButtonVariant::Secondary,
                                .font = fonts.sans,
                                .componentSize = Ui::ComponentSize::Small}) &&
                    command.command == EditorWorkspaceViewCommand::None) {
                    command.command = EditorWorkspaceViewCommand::NavigatePlayDecisionGraphProblem;
                    command.playDecisionGraphNavigation =
                        PlayDecisionGraphNavigationRequest{problem->scene, problem->tick, problem->agent, problem->graph, problem->node};
                }
            }
            if (viewModel.playDecisionGraphUnavailable)
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("ai_problem_graph_unavailable"), Theme::Muted(), fonts);
            if (!problem->entity || !viewModel.playDecisionObjectAvailable) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("ai_problem_object_unavailable"), Theme::Muted(), fonts);
                return;
            }
            if (Ui::Button({.label = text("ai_problem_select_object").c_str(),
                            .variant = Ui::ButtonVariant::Secondary,
                            .font = fonts.sans,
                            .componentSize = Ui::ComponentSize::Small}) &&
                command.command == EditorWorkspaceViewCommand::None) {
                command.command = EditorWorkspaceViewCommand::NavigatePlayDecisionProblem;
                command.playDecisionNavigation = PlayDecisionNavigationRequest{problem->tick, problem->agent, *problem->entity};
            }
        }

        /** @brief Opens the existing project Input Mapping surface from paused Play. */
        void DrawPausedInputMapping(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &command,
                                    const EditorGuiContext &context) {
            if (viewModel.playState != EditorPlayState::Paused)
                return;
            constexpr auto panelId = InputMappingPanel::kPanelId;
            const auto placement = viewModel.panelDockAreas.find(panelId);
            if (placement == viewModel.panelDockAreas.end())
                return;
            const auto &label = InputMappingPanel::kTextScope.Text(context.localization, "title");
            if (Ui::Button({.label = label.c_str(),
                            .variant = Ui::ButtonVariant::Secondary,
                            .font = context.theme.fonts.sans,
                            .componentSize = Ui::ComponentSize::Small})) {
                command.command = EditorWorkspaceViewCommand::ChangeActivePanel;
                command.targetIndex = static_cast<int>(placement->second);
                command.stringPayload = std::string{panelId};
            }
        }
    }  // namespace

    /** @copydoc GamePanel::OnAttach */
    void GamePanel::OnAttach(PanelContext &context) {
        viewportRenderer_ = context.viewportRenderer;
    }

    /** @copydoc GamePanel::OnDetach */
    void GamePanel::OnDetach() {
        viewportRenderer_ = nullptr;
    }

    /** @copydoc GamePanel::DrawIcon */
    void GamePanel::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) {
        const float originX = position.x + (size.x - 14.0F) * 0.5F;
        const float originY = position.y + (size.y - 14.0F) * 0.5F;
        drawList->AddRect(ImVec2(originX + 1.0F, originY + 2.0F), ImVec2(originX + 13.0F, originY + 12.0F), color, 2.0F, 0, 1.5F);
        drawList->AddTriangleFilled(ImVec2(originX + 5.0F, originY + 4.5F), ImVec2(originX + 10.0F, originY + 7.0F),
                                    ImVec2(originX + 5.0F, originY + 9.5F), color);
    }

    void GamePanel::RequestViewport(const float width, const float height) {
        if (!viewportRenderer_)
            return;
        const auto scale = ImGui::GetIO().DisplayFramebufferScale;
        const auto pixels = RequestGameViewportPixels(width, height, scale.x, scale.y);
        viewportRenderer_->RequestExtent({pixels.width, pixels.height});
        viewportRenderer_->RequestGrid({.visible = false});
        viewportRenderer_->RequestLightVisualizer({});
    }

    void GamePanel::DrawUnavailable(const ImVec2 &origin, const float width, const float height, const EditorWorkspaceViewModel &viewModel,
                                    const EditorGuiContext &context) const {
        const auto fallback = GameViewportPlaceholder(viewModel.playViewSource);
        const std::string message = !viewModel.playError.empty() ? viewModel.playError : kTextScope.Text(context.localization, fallback);
        const ImVec2 extent = ImGui::CalcTextSize(message.c_str());
        ImGui::SetCursorScreenPos(
            ImVec2(origin.x + std::max(0.0F, (width - extent.x) * 0.5F), origin.y + std::max(0.0F, (height - extent.y) * 0.5F)));
        ImGui::TextUnformatted(message.c_str());
    }

    /** @copydoc GamePanel::DrawPanel */
    void GamePanel::DrawPanel(const ImVec2 &, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                              EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        const bool visible =
            ImGui::BeginChild("##GameContent", size, false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);
        if (!visible) {
            ImGui::EndChild();
            ImGui::PopStyleVar();
            return;
        }
        if (viewModel.playViewSource != EditorPlayViewSource::AuthoredCamera) {
            const auto key = viewModel.playViewSource == EditorPlayViewSource::Simulator ? "simulator_preview" : "xr_mirror";
            ImGui::TextWrapped("%s", kTextScope.Text(context.localization, key).c_str());
        }
        DrawPausedInputMapping(viewModel, command, context);
        DrawDecisionProblem(viewModel, command, context);
        DrawAgentInspection(viewModel, command, context);
        const auto origin = ImGui::GetCursorScreenPos();
        const float height = std::max(0.0F, ImGui::GetContentRegionAvail().y);
        RequestViewport(size.x, height);
        const auto texture = viewportRenderer_ ? viewportRenderer_->TextureView() : EditorViewportTextureView{};
        const auto imageRoute = ResolveGameViewportImage({.state = viewModel.playState,
                                                         .source = viewModel.playViewSource,
                                                         .simulatorAvailable = viewModel.simulatorPreviewAvailable,
                                                         .hasRenderer = viewportRenderer_ != nullptr,
                                                         .hasTexture = texture.IsValid()});
        if (imageRoute == GameViewportImageRoute::SelectedXr ||
            (imageRoute == GameViewportImageRoute::NeedsReadyRenderer && viewportRenderer_->IsReady())) {
            ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(texture.textureId), origin,
                                                 ImVec2(origin.x + size.x, origin.y + height), ImVec2(texture.u0, texture.v0),
                                                 ImVec2(texture.u1, texture.v1));
        } else
            DrawUnavailable(origin, size.x, height, viewModel, context);
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }
}  // namespace Horo::Editor
