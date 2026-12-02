#include "EditorXRSimulatorControlsView.h"

#include "Horo/Editor/EditorUiComponents.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "Horo/Editor/XRSimulatorPanel.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include <imgui.h>

namespace Horo::Editor {
    void XRSimulatorPanel::OnAttach(PanelContext &context) {
        model_ = context.xrSimulator;
        artifacts_ = context.xrSimulatorArtifacts;
    }

    void XRSimulatorPanel::OnDetach() {
        model_ = nullptr;
        artifacts_.reset();
        status_.clear();
    }

    void XRSimulatorPanel::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, ImU32 color) {
        drawList->AddRect(ImVec2(position.x + 3, position.y + 6), ImVec2(position.x + size.x - 3, position.y + size.y - 6), color, 4);
    }

    bool XRSimulatorPanel::Button(const EditorGuiContext &context, const char *key) const {
        return Ui::Button({.label = kTextScope.Text(context.localization, key).c_str(), .size = {ImGui::GetContentRegionAvail().x, 0}});
    }

    void XRSimulatorPanel::ResultMessage(const Result<void> &result) {
        status_ = result.HasError() ? result.ErrorValue().message : std::string{};
    }

    void XRSimulatorPanel::Apply(const XRSimulatorView &snapshot, const XRSimulatorCommandKind kind) {
        ResultMessage(model_->Apply({snapshot.state.session.session, kind, {}}));
    }

    void XRSimulatorPanel::DrawPlay(const XRSimulatorView &snapshot, const EditorWorkspaceViewModel &viewModel,
                                    EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        if (viewModel.playState == EditorPlayState::Paused) {
            if (Button(context, "run"))
                command.command = EditorWorkspaceViewCommand::ResumePlay;
            if (Button(context, "step")) {
                ResultMessage(model_->Apply({snapshot.state.session.session, XRSimulatorCommandKind::Step, {}}));
                if (status_.empty())
                    command.command = EditorWorkspaceViewCommand::StepPlay;
            }
        } else if (Button(context, "pause"))
            command.command = EditorWorkspaceViewCommand::PausePlay;
        if (Button(context, "reset"))
            Apply(snapshot, XRSimulatorCommandKind::Reset);
    }

    bool XRSimulatorPanel::DrawSource(XR::XRSimulatorStep &controls, const std::size_t index, const EditorGuiContext &context) {
        return DrawXRSimulatorSource(controls, index, kTextScope, context.localization);
    }

    void XRSimulatorPanel::DrawControls(const XRSimulatorView &snapshot, const EditorGuiContext &context) {
        auto controls = snapshot.controls;
        bool changed{};
        for (std::size_t index = 0; index < controls.sourceCount; ++index)
            changed |= DrawSource(controls, index, context);
        changed |= DrawXRSimulatorMovement(controls, kTextScope, context.localization);
        if (changed)
            ResultMessage(model_->Apply({snapshot.state.session.session, XRSimulatorCommandKind::Controls, controls}));
    }

    void XRSimulatorPanel::DrawHands(const XRSimulatorView &snapshot, const EditorGuiContext &context) {
        const bool enableHands = Button(context, "enable_hands");
        auto controls = snapshot.controls;
        if (DrawXRSimulatorHands(controls, selectedJoint_, enableHands, kTextScope, context.localization))
            ResultMessage(model_->Apply({snapshot.state.session.session, XRSimulatorCommandKind::Controls, controls}));
    }

    void XRSimulatorPanel::DrawEvents(const XRSimulatorView &snapshot, const EditorGuiContext &context) {
        constexpr std::array events{XR::XRSessionEvent::FocusLost, XR::XRSessionEvent::BecameFocused, XR::XRSessionEvent::SessionLost};
        constexpr std::array keys{"focus_lost", "focused", "session_lost"};
        for (std::size_t index = 0; index < events.size(); ++index) {
            if (!Button(context, keys[index]))
                continue;
            XR::XRSimulatorStep step;
            step.event = events[index];
            step.executeFrame = false;
            step.shouldRender = false;
            step.deltaNanoseconds = 0;
            ResultMessage(model_->Apply({snapshot.state.session.session, XRSimulatorCommandKind::Controls, step}));
        }
        if (Button(context, "tracking_lost")) {
            auto controls = snapshot.controls;
            for (std::size_t index = 0; index < controls.sourceCount; ++index) {
                controls.sources[index].state = XR::XRTrackedDeviceState::TrackingLost;
                controls.sources[index].pose.positionValid = false;
                controls.sources[index].pose.orientationValid = false;
            }
            controls.jointCount = 0;
            ResultMessage(model_->Apply({snapshot.state.session.session, XRSimulatorCommandKind::Controls, controls}));
        }
    }

    void XRSimulatorPanel::DrawCapture(const XRSimulatorView &snapshot, const EditorGuiContext &context) {
        using enum Horo::Editor::XRSimulatorCommandKind;
        if (Button(context, "record"))
            Apply(snapshot, ArmCapture);
        if (Button(context, "finish_record"))
            Apply(snapshot, StopCapture);
        if (Button(context, "cancel_record"))
            Apply(snapshot, CancelCapture);
        if (Button(context, "replay"))
            Apply(snapshot, Replay);
        constexpr std::array states{"capture_idle",    "capture_armed",  "capture_recording", "capture_complete",
                                    "capture_partial", "capture_failed", "capture_cancelled"};
        if (const auto index = static_cast<std::size_t>(snapshot.state.capture.state); index < states.size())
            ImGui::TextWrapped("%s", kTextScope.Text(context.localization, states[index]).c_str());
        ImGui::Text("%s: %zu; %s: %zu", kTextScope.Text(context.localization, "captured_steps").c_str(), snapshot.state.capture.steps,
                    kTextScope.Text(context.localization, "dropped_steps").c_str(), snapshot.state.capture.dropped);
    }

    void XRSimulatorPanel::DrawArtifacts(const XRSimulatorView &snapshot, const EditorGuiContext &context) {
        const auto port = artifacts_.lock();
        if (!port)
            return;
        ImGui::TextWrapped("%s", kTextScope.Text(context.localization, "import_path").c_str());
        static_cast<void>(Ui::InputTextControl("##simulator.import", importPath_.data(), importPath_.size(), context.theme.fonts));
        if (Button(context, "import")) {
            const auto bytes = port->ReadScenario(importPath_.data());
            if (bytes.HasError())
                status_ = bytes.ErrorValue().message;
            else
                ResultMessage(model_->Import(snapshot.state.session.session, bytes.Value()));
        }
        ImGui::TextWrapped("%s", kTextScope.Text(context.localization, "capture_name").c_str());
        static_cast<void>(Ui::InputTextControl("##simulator.capture", captureName_.data(), captureName_.size(), context.theme.fonts));
        if (Button(context, "export")) {
            const auto bytes = model_->Export(snapshot.state.session.session);
            if (bytes.HasError()) {
                status_ = bytes.ErrorValue().message;
                return;
            }
            AtomicFileReplacementReceipt receipt;
            const auto written = port->WriteCapture(captureName_.data(), bytes.Value(), receipt);
            ResultMessage(written);
            if (receipt.WasCommitted()) {
                status_ = std::string{port->PublicationNamespace()} + "/" + captureName_.data() +
                          (written.HasError() ? ": " + written.ErrorValue().message : std::string{});
            }
        }
    }

    void XRSimulatorPanel::DrawPanel(const ImVec2 &, const ImVec2 &, const EditorWorkspaceViewModel &viewModel,
                                     EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        ImGui::TextWrapped("%s", kTextScope.Text(context.localization, "evidence").c_str());
        const auto snapshot = model_ ? model_->Snapshot() : XRSimulatorView{};
        if (!snapshot.available) {
            ImGui::TextWrapped("%s", kTextScope.Text(context.localization, "inactive").c_str());
            if (model_ && Button(context, "start"))
                command.command = EditorWorkspaceViewCommand::StartPlay;
            return;
        }
        DrawPlay(snapshot, viewModel, command, context);
        DrawControls(snapshot, context);
        DrawHands(snapshot, context);
        DrawEvents(snapshot, context);
        DrawCapture(snapshot, context);
        DrawArtifacts(snapshot, context);
        if (!status_.empty())
            ImGui::TextWrapped("%s", status_.c_str());
    }
}  // namespace Horo::Editor
