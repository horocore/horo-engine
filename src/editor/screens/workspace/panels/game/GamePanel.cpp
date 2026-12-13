#include "editor/screens/workspace/panels/game/GamePanel.h"

#include "GamePanelView.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "editor/renderer/EditorViewportSurface.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "EditorPlayState.h"
#include "editor/screens/workspace/gameplay/PlayWorkspaceInspection.h"
#include "editor/screens/workspace/panels/input_mapping/InputMappingIdentity.h"
#include "editor/screens/workspace/panels/viewport/ViewportPlayCaptions.h"

#include <imgui.h>
#include <memory>
#include <optional>
#include <string>
#include <variant>

namespace Horo::Editor {
    namespace {
        /** @brief Uses the existing viewport binding for one synchronous panel draw. */
        class BoundGameViewport final : public GamePanelViewport {
        public:
            explicit BoundGameViewport(IEditorViewportSurface &renderer) noexcept : renderer_(renderer) {}

            /** @copydoc GamePanelViewport::RequestImage */
            GamePanelImage RequestImage(const GameViewportPixelExtent extent) noexcept override {
                renderer_.RequestExtent({extent.width, extent.height});
                renderer_.RequestGrid({.visible = false});
                renderer_.RequestLightVisualizer({});
                const auto texture = renderer_.TextureView();
                return {texture.textureId, texture.u0, texture.v0, texture.u1, texture.v1};
            }

            /** @copydoc GamePanelViewport::IsReady */
            bool IsReady() const noexcept override {
                return renderer_.IsReady();
            }

        private:
            IEditorViewportSurface &renderer_;
        };

        /** @brief Resolves the current placement of the Input Mapping panel while paused. */
        std::optional<WorkspaceDockArea> PausedInputMappingDock(const EditorWorkspaceViewModel &viewModel) {
            if (viewModel.playState != EditorPlayState::Paused)
                return std::nullopt;
            const auto &areas = viewModel.DockLayout().panelDockAreas;
            const auto placement = areas.find(kInputMappingPanelId);
            return placement == areas.end() ? std::nullopt : std::optional{placement->second};
        }

        /** @brief Routes the chosen action using the same displayed diagnostic and dock placement. */
        struct WorkspaceGameActionWriter {
            EditorWorkspaceViewCommandData &command;
            std::optional<WorkspaceDockArea> inputMappingDock;
            const EditorPlayDecisionProblem *problem;

            void operator()(std::monostate) const noexcept {}

            void operator()(GameOpenInputMapping) const {
                command.command = EditorWorkspaceViewCommand::ChangeActivePanel;
                command.targetIndex = static_cast<int>(*inputMappingDock);
                command.stringPayload = std::string{kInputMappingPanelId};
            }

            void operator()(const EditorPlayDecisionDebugCommand &action) const {
                command.command = EditorWorkspaceViewCommand::ControlPlayDecision;
                command.playDecisionDebugCommand = std::make_shared<const EditorPlayDecisionDebugCommand>(action);
            }

            void operator()(const EditorPlayDecisionReloadRequest &request) const {
                command.command = EditorWorkspaceViewCommand::ReloadPlayDecision;
                command.playDecisionReload = std::make_shared<const EditorPlayDecisionReloadRequest>(request);
            }

            void operator()(GameDecisionProblemAction action) const {
                switch (action) {
                    case GameDecisionProblemAction::None:
                        break;
                    case GameDecisionProblemAction::OpenGraph:
                        command.command = EditorWorkspaceViewCommand::NavigatePlayDecisionGraphProblem;
                        command.playDecisionGraphNavigation =
                            PlayDecisionGraphNavigationRequest{problem->scene, problem->tick, problem->agent, problem->graph,
                                                               problem->node};
                        break;
                    case GameDecisionProblemAction::SelectObject:
                        command.command = EditorWorkspaceViewCommand::NavigatePlayDecisionProblem;
                        command.playDecisionNavigation = PlayDecisionNavigationRequest{problem->tick, problem->agent, *problem->entity};
                        break;
                }
            }
        };
    }  // namespace

    /** @copydoc GamePanel::OnAttach */
    void GamePanel::OnAttach(PanelContext &context) {
        viewportSurface_ = context.viewportRenderer;
    }

    /** @copydoc GamePanel::OnDetach */
    void GamePanel::OnDetach() {
        viewportSurface_ = nullptr;
    }

    /** @copydoc GamePanel::DrawIcon */
    void GamePanel::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) {
        const float originX = position.x + (size.x - 14.0F) * 0.5F;
        const float originY = position.y + (size.y - 14.0F) * 0.5F;
        drawList->AddRect(ImVec2(originX + 1.0F, originY + 2.0F), ImVec2(originX + 13.0F, originY + 12.0F), color, 2.0F, 0, 1.5F);
        drawList->AddTriangleFilled(ImVec2(originX + 5.0F, originY + 4.5F), ImVec2(originX + 10.0F, originY + 7.0F),
                                    ImVec2(originX + 5.0F, originY + 9.5F), color);
    }

    /** @copydoc GamePanel::DrawPanel */
    void GamePanel::DrawPanel(const ImVec2 &, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                              EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        const auto inputMappingDock = PausedInputMappingDock(viewModel);
        const auto &inspection = viewModel.PlayInspection();
        const auto *problem = inspection.decisionProblem ? &*inspection.decisionProblem : nullptr;
        const GamePanelFrame frame{
            .state = viewModel.playState,
            .source = viewModel.playViewSource,
            .simulatorAvailable = viewModel.simulatorPreviewAvailable,
            .playError = viewModel.playError,
            .decisionProblem = problem ? std::optional{GameDecisionProblemView{.problem = *problem,
                                                                               .graphUnavailable = inspection.decisionGraphUnavailable,
                                                                               .objectAvailable = inspection.decisionObjectAvailable}}
                                       : std::nullopt,
            .aiPolicy = inspection.aiPolicy ? &*inspection.aiPolicy : nullptr,
            .agentHistory = inspection.agents,
            .debug = inspection.decisionDebug ? &*inspection.decisionDebug : nullptr,
            .decisionReload =
                {
                    .request = inspection.decisionReload ? &*inspection.decisionReload : nullptr,
                    .outcome = inspection.decisionReloadOutcome ? &*inspection.decisionReloadOutcome : nullptr,
                },
            .inputMappingLabel = inputMappingDock ? &kInputMappingTextScope.Text(context.localization, "title") : nullptr,
            .canRequestDecisionAction = command.command == EditorWorkspaceViewCommand::None,
            .captions = {context.playCaptions, &DrawViewportPlayCaptions},
        };
        std::optional<BoundGameViewport> viewport;
        if (viewportSurface_)
            viewport.emplace(*viewportSurface_);
        const auto draw =
            DrawGamePanel(size, frame, viewport ? &*viewport : nullptr, agentInspection_, {context.localization, context.theme.fonts});
        if (draw.visibleAgent)
            command.visiblePlayDecisionInspector = draw.visibleAgent;
        std::visit(WorkspaceGameActionWriter{command, inputMappingDock, problem}, draw.action);
    }
}  // namespace Horo::Editor
