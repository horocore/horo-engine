#include "Horo/Editor/WorkspacePanelContext.h"
#include "Horo/Editor/XRSimulatorPanel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/xr/EditorXRSimulatorPanelView.h"

namespace Horo::Editor {
    /** @copydoc XRSimulatorPanel::XRSimulatorPanel */
    XRSimulatorPanel::XRSimulatorPanel() : IWorkspacePanel(kTextScope), view_(std::make_unique<XRSimulatorPanelView>(kTextScope)) {}

    /** @copydoc XRSimulatorPanel::XRSimulatorPanel */
    XRSimulatorPanel::XRSimulatorPanel(const XRSimulatorPanel &other)
        : IWorkspacePanel(other), view_(std::make_unique<XRSimulatorPanelView>(*other.view_)) {}

    /** @copydoc XRSimulatorPanel::~XRSimulatorPanel */
    XRSimulatorPanel::~XRSimulatorPanel() = default;

    /** @copydoc XRSimulatorPanel::OnAttach */
    void XRSimulatorPanel::OnAttach(PanelContext &context) {
        view_->Attach(context.xrSimulator, context.xrSimulatorArtifacts);
    }

    /** @copydoc XRSimulatorPanel::OnDetach */
    void XRSimulatorPanel::OnDetach() {
        view_->Detach();
    }

    /** @copydoc XRSimulatorPanel::DrawIcon */
    void XRSimulatorPanel::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, ImU32 color) {
        XRSimulatorPanelView::DrawIcon(drawList, position, size, color);
    }

    /** @copydoc XRSimulatorPanel::DrawPanel */
    void XRSimulatorPanel::DrawPanel(const ImVec2 &, const ImVec2 &, const EditorWorkspaceViewModel &viewModel,
                                     EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        switch (view_->Draw(viewModel.playState, context, viewModel.primarySelection.has_value(), viewModel.playViewSource)) {
            case XRSimulatorPlayAction::Setup:
                command.menuInvocation = EditorMenuInvocation{EditorMenuAction::OpenXrSetup, std::nullopt};
                break;
            case XRSimulatorPlayAction::Stop:
                command.command = EditorWorkspaceViewCommand::StopPlay;
                break;
            case XRSimulatorPlayAction::Bind:
                command.command = EditorWorkspaceViewCommand::BindXrSimulator;
                break;
            case XRSimulatorPlayAction::Release:
                command.command = EditorWorkspaceViewCommand::ReleaseXrSimulator;
                break;
            case XRSimulatorPlayAction::Start:
                command.command = EditorWorkspaceViewCommand::StartPlay;
                break;
            case XRSimulatorPlayAction::Resume:
                command.command = EditorWorkspaceViewCommand::ResumePlay;
                break;
            case XRSimulatorPlayAction::Pause:
                command.command = EditorWorkspaceViewCommand::PausePlay;
                break;
            case XRSimulatorPlayAction::Step:
                command.command = EditorWorkspaceViewCommand::StepPlay;
                break;
            case XRSimulatorPlayAction::None:
                break;
        }
    }
}  // namespace Horo::Editor
