#include "EditorXRSimulatorPanelView.h"

#include "EditorXRSimulatorControlsView.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Foundation/Platform.h"

#include <algorithm>
#include <imgui.h>
#include <utility>

namespace Horo::Editor {
    /** @copydoc XRSimulatorPanelView::XRSimulatorPanelView */
    XRSimulatorPanelView::XRSimulatorPanelView(const GuiLocalizationScope textScope) : textScope_(textScope) {
        constexpr char defaultCaptureName[] = "capture.json";
        std::ranges::copy(defaultCaptureName, captureName_.begin());
    }

    /** @copydoc XRSimulatorPanelView::Attach */
    void XRSimulatorPanelView::Attach(XRSimulatorModel *model, std::weak_ptr<IXRSimulatorArtifacts> artifacts) noexcept {
        model_ = model;
        artifacts_ = std::move(artifacts);
    }

    /** @copydoc XRSimulatorPanelView::Detach */
    void XRSimulatorPanelView::Detach() noexcept {
        model_ = nullptr;
        artifacts_.reset();
        ClearStatus();
    }

    /** @copydoc XRSimulatorPanelView::DrawIcon */
    void XRSimulatorPanelView::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, ImU32 color) {
        const ImVec2 c{position.x + size.x * 0.5F, position.y + size.y * 0.5F};
        const ImVec2 visor[]{{c.x - 9, c.y + 3}, {c.x - 8, c.y - 4}, {c.x - 6, c.y - 5}, {c.x + 6, c.y - 5},
                             {c.x + 8, c.y - 4}, {c.x + 9, c.y + 3}, {c.x + 7, c.y + 5}, {c.x + 3, c.y + 5},
                             {c.x, c.y + 2},     {c.x - 3, c.y + 5}, {c.x - 7, c.y + 5}};
        drawList->AddPolyline(visor, 11, color, ImDrawFlags_Closed, 1.5F);
        drawList->AddCircleFilled({c.x - 4, c.y}, 1.6F, color);
        drawList->AddCircleFilled({c.x + 4, c.y}, 1.6F, color);
    }

    /** @copydoc XRSimulatorPanelView::Button */
    bool XRSimulatorPanelView::Button(const EditorGuiContext &context, const char *key, ActionStyle style) const {
        return Ui::Button({.label = textScope_.Text(context.localization, key).c_str(),
                           .variant = style == ActionStyle::Primary ? Ui::ButtonVariant::Primary : Ui::ButtonVariant::Secondary,
                           .style = {.width = Ui::StyleWidth::FillAvailable}});
    }

    /** @copydoc XRSimulatorPanelView::ClearStatus */
    void XRSimulatorPanelView::ClearStatus() {
        status_.clear();
        hasError_ = false;
    }

    /** @copydoc XRSimulatorPanelView::ReportError */
    void XRSimulatorPanelView::ReportError(const Error &error) {
        hasError_ = true;
        status_ = error.code.Value();
        if (!error.message.empty())
            status_ += ": " + error.message;
    }

    /** @copydoc XRSimulatorPanelView::ResultMessage */
    void XRSimulatorPanelView::ResultMessage(const Result<void> &result) {
        if (result.HasError()) {
            ReportError(result.ErrorValue());
            return;
        }
        ClearStatus();
    }

    /** @copydoc XRSimulatorPanelView::Apply */
    void XRSimulatorPanelView::Apply(const XRSimulatorView &snapshot, const XRSimulatorCommandKind kind) {
        ResultMessage(model_->Apply({snapshot.state.session.session, kind, {}}));
    }

    /** @copydoc XRSimulatorPanelView::DrawPlay */
    XRSimulatorPlayAction XRSimulatorPanelView::DrawPlay(const XRSimulatorView &snapshot, const EditorPlayState playState,
                                                         const EditorGuiContext &context) {
        XRSimulatorPlayAction action = XRSimulatorPlayAction::None;
        if (playState == EditorPlayState::Paused) {
            if (Button(context, "run", ActionStyle::Primary))
                action = XRSimulatorPlayAction::Resume;
            if (Button(context, "step")) {
                const auto stepped = model_->Apply({snapshot.state.session.session, XRSimulatorCommandKind::Step, {}});
                ResultMessage(stepped);
                if (stepped.HasValue())
                    action = XRSimulatorPlayAction::Step;
            }
        } else if (Button(context, "pause", ActionStyle::Primary))
            action = XRSimulatorPlayAction::Pause;
        if (Button(context, "reset"))
            Apply(snapshot, XRSimulatorCommandKind::Reset);
        return action;
    }

    /** @copydoc XRSimulatorPanelView::DrawControls */
    void XRSimulatorPanelView::DrawControls(const XRSimulatorView &snapshot, const EditorGuiContext &context) {
        using enum XR::XRTrackedDeviceRole;
        auto controls = snapshot.controls;
        bool changed = CanEnableXRSimulatorAim(controls, LeftController) && Button(context, "enable_left_aim") &&
                       EnableXRSimulatorAim(controls, LeftController);
        changed |= CanEnableXRSimulatorAim(controls, RightController) && Button(context, "enable_right_aim") &&
                   EnableXRSimulatorAim(controls, RightController);
        for (std::size_t index = 0; index < controls.sourceCount; ++index)
            changed |= DrawXRSimulatorSource(controls, index, textScope_, context.localization);
        changed |= DrawXRSimulatorMovement(controls, textScope_, context.localization);
        if (changed)
            ResultMessage(model_->Apply({snapshot.state.session.session, XRSimulatorCommandKind::Controls, controls}));
    }

    /** @copydoc XRSimulatorPanelView::DrawHands */
    void XRSimulatorPanelView::DrawHands(const XRSimulatorView &snapshot, const EditorGuiContext &context) {
        auto controls = snapshot.controls;
        const bool enableHands = controls.jointCount == 0 && Button(context, "enable_hands");
        if (DrawXRSimulatorHands(controls, selectedJoint_, enableHands, textScope_, context.localization))
            ResultMessage(model_->Apply({snapshot.state.session.session, XRSimulatorCommandKind::Controls, controls}));
    }

    /** @copydoc XRSimulatorPanelView::DrawEvents */
    void XRSimulatorPanelView::DrawEvents(const XRSimulatorView &snapshot, const EditorGuiContext &context) {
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

    /** @copydoc XRSimulatorPanelView::DrawCapture */
    void XRSimulatorPanelView::DrawCapture(const XRSimulatorView &snapshot, const EditorGuiContext &context) {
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
            ImGui::TextWrapped("%s", textScope_.Text(context.localization, states[index]).c_str());
        ImGui::Text("%s: %zu; %s: %zu", textScope_.Text(context.localization, "captured_steps").c_str(), snapshot.state.capture.steps,
                    textScope_.Text(context.localization, "dropped_steps").c_str(), snapshot.state.capture.dropped);
    }

    /** @copydoc XRSimulatorPanelView::DrawArtifacts */
    void XRSimulatorPanelView::DrawArtifacts(const XRSimulatorView &snapshot, const EditorGuiContext &context) {
        const auto port = artifacts_.lock();
        if (!port)
            return;
        ImGui::TextWrapped("%s", textScope_.Text(context.localization, "import_path").c_str());
        static_cast<void>(Ui::InputTextControl("##simulator.import", importPath_.data(), importPath_.size(), context.theme.fonts));
        if (Button(context, "import"))
            ImportScenario(snapshot.state.session.session, *port);
        ImGui::TextWrapped("%s", textScope_.Text(context.localization, "capture_name").c_str());
        static_cast<void>(Ui::InputTextControl("##simulator.capture", captureName_.data(), captureName_.size(), context.theme.fonts));
        if (Button(context, "export"))
            ExportCapture(snapshot.state.session.session, *port);
    }

    /** @copydoc XRSimulatorPanelView::ImportScenario */
    void XRSimulatorPanelView::ImportScenario(const XR::XRSessionId &session, IXRSimulatorArtifacts &port) {
        const auto bytes = port.ReadScenario(importPath_.data());
        if (bytes.HasError()) {
            ReportError(bytes.ErrorValue());
            return;
        }
        ResultMessage(model_->Import(session, bytes.Value()));
    }

    /** @copydoc XRSimulatorPanelView::ExportCapture */
    void XRSimulatorPanelView::ExportCapture(const XR::XRSessionId &session, IXRSimulatorArtifacts &port) {
        const auto bytes = model_->Export(session);
        if (bytes.HasError()) {
            ReportError(bytes.ErrorValue());
            return;
        }
        AtomicFileReplacementReceipt receipt;
        const auto written = port.WriteCapture(captureName_.data(), bytes.Value(), receipt);
        ResultMessage(written);
        if (receipt.WasCommitted()) {
            status_ = std::string{port.PublicationNamespace()} + "/" + captureName_.data() + (hasError_ ? ": " + status_ : std::string{});
        }
    }

    /** @copydoc XRSimulatorPanelView::DrawHeadsetPlay */
    XRSimulatorPlayAction XRSimulatorPanelView::DrawHeadsetPlay(const EditorPlayState state, const EditorGuiContext &context) const {
        using enum XRSimulatorPlayAction;
        if (state == EditorPlayState::Idle || state == EditorPlayState::Failed)
            return Button(context, "headset_play", ActionStyle::Primary) ? Start : None;
        if (state == EditorPlayState::Playing && Button(context, "pause"))
            return Pause;
        if (state == EditorPlayState::Paused && Button(context, "run"))
            return Resume;
        if ((state == EditorPlayState::Playing || state == EditorPlayState::Paused) && Button(context, "headset_stop"))
            return Stop;
        return None;
    }

    /** @copydoc XRSimulatorPanelView::Draw */
    XRSimulatorPlayAction XRSimulatorPanelView::Draw(const EditorPlayState playState, const EditorGuiContext &context,
                                                     const bool hasSelection, const EditorPlayViewSource source) {
        const auto heading = [&](const char *key) {
            ImGui::PushTextWrapPos(0.0F);
            Ui::SectionTitle(textScope_.Text(context.localization, key).c_str(), context.theme.fonts);
            ImGui::PopTextWrapPos();
        };
        const auto hint = [&](const char *key) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, textScope_.Text(context.localization, key), Theme::Muted(),
                            context.theme.fonts);
        };
        heading("headset");
        const bool native = !model_ && source == EditorPlayViewSource::SelectedXr;
        hint(native ? "headset_selected" : "headset_required");
        if ((playState == EditorPlayState::Idle || playState == EditorPlayState::Failed) && Button(context, "headset_setup"))
            return XRSimulatorPlayAction::Setup;
        if (native)
            return DrawHeadsetPlay(playState, context);
        if (!model_)
            return XRSimulatorPlayAction::None;
        ImGui::Separator();
        heading("simulator");
        hint("evidence");
        ImGui::Separator();
        const auto snapshot = model_ ? model_->Snapshot() : XRSimulatorView{};
        if (!snapshot.available || statusSession_ != snapshot.state.session.session) {
            statusSession_ = snapshot.state.session.session;
            ClearStatus();
        }
        if (!snapshot.available) {
            heading("origin_title");
            const bool stopped = playState == EditorPlayState::Idle || playState == EditorPlayState::Failed;
            if (!stopped) {
                hint("stop_first");
                return XRSimulatorPlayAction::None;
            }
            if (snapshot.binding == XRSimulatorBinding::Unbound) {
                hint("select_root");
                return hasSelection && Button(context, "bind", ActionStyle::Primary) ? XRSimulatorPlayAction::Bind
                                                                                     : XRSimulatorPlayAction::None;
            }
            ImGui::TextWrapped("%s", textScope_.Text(context.localization, "inactive").c_str());
            if (Button(context, "start", ActionStyle::Primary))
                return XRSimulatorPlayAction::Start;
            return snapshot.binding == XRSimulatorBinding::Bound && Button(context, "release") ? XRSimulatorPlayAction::Release
                                                                                               : XRSimulatorPlayAction::None;
        }
        // Keep feedback above the controls even when the simulator fills several scroll pages.
        if (hasError_)
            ImGui::TextWrapped("%s", textScope_.Text(context.localization, "error").c_str());
        if (!status_.empty())
            ImGui::TextWrapped("%s", status_.c_str());
        heading("controls_title");
        const auto action = DrawPlay(snapshot, playState, context);
        DrawControls(snapshot, context);
        DrawHands(snapshot, context);
        heading("events_title");
        DrawEvents(snapshot, context);
        heading("capture_title");
        DrawCapture(snapshot, context);
        DrawArtifacts(snapshot, context);
        return action;
    }
}  // namespace Horo::Editor
