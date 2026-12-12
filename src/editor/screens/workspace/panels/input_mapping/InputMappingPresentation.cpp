#include "InputMappingPresentation.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "InputMappingBindings.h"
#include "InputMappingIdentity.h"

#include <algorithm>
#include <concepts>
#include <imgui.h>
#include <imgui_internal.h>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Detects a pointer gesture from the same committed frame that Input would otherwise capture. */
        bool IsPointerGesture(const Input::PointerState &pointer) noexcept {
            return std::ranges::any_of(pointer.buttons, &Input::ButtonState::pressed) || pointer.wheelX != 0.0F || pointer.wheelY != 0.0F;
        }

        /** @brief Preserves accessibility settings, component and direction when replacing a binding. */
        InputMappingBindingChange CapturedBindingChange(const Input::ActionDescriptor &action, const Input::InputBindingProfile &profile,
                                                        const std::optional<std::size_t> index, Input::InputBinding captured) {
            Input::BindingOverride change{action.id, EffectiveInputBindings(action, profile)};
            if (index && *index < change.bindings.size()) {
                const auto &previous = change.bindings[*index];
                captured.component = previous.component;
                captured.accessibility = previous.accessibility;
                captured.scale *= previous.scale;
                change.bindings[*index] = captured;
            } else {
                change.bindings.push_back(captured);
            }
            return {std::move(change), true};
        }

        /** @brief Displays required unbound action identities alongside the saved-profile validation result. */
        std::string SavedProfileStatus(const Input::BindingValidationReport &report, const ILocalizationService &localization) {
            std::string status =
                kInputMappingTextScope.Text(localization, report.IsValid() ? "saved_profile_valid" : "saved_profile_invalid");
            for (const auto &diagnostic : report.diagnostics) {
                if (diagnostic.code != Input::BindingDiagnosticCode::RequiredActionUnbound)
                    continue;
                status += '\n';
                status += kInputMappingTextScope.Text(localization, "unbound_required_action");
                status += ' ';
                status += diagnostic.action.Value();
            }
            return status;
        }
    }  // namespace

    /** @copydoc InputMappingPresentation::Draw */
    std::optional<GyroscopeBindingEditRequest> InputMappingPresentation::Draw(const ImVec2 &position, const ImVec2 &size,
                                                                              Input::InputRouter *input,
                                                                              const InputMappingProfileSource &source,
                                                                              const EditorGuiContext &context) {
        if (checkedProfile_ && (!input || checkedProfile_->owner != input || !checkedProfile_->revision ||
                                input->RoutingState({}).configurationRevision != checkedProfile_->revision)) {
            checkedProfile_.reset();
            status_.clear();
        }
        // The frame that completes capture must not activate any other panel control.
        const bool capturing = capture_.has_value();
        ImGui::BeginDisabled(capturing);
        view_.DrawPagePicker(size.x, context);
        ImGui::EndDisabled();
        const float usedHeight = ImGui::GetCursorScreenPos().y - position.y;
        const ImVec2 contentSize{std::max(1.0F, std::min(size.x, ImGui::GetContentRegionAvail().x)),
                                 std::max(1.0F, std::min(size.y - usedHeight, ImGui::GetContentRegionAvail().y))};
        ImGui::BeginChild("##InputMappingContent", contentSize, false, ImGuiWindowFlags_NoSavedSettings);
        std::optional<GyroscopeBindingEditRequest> request;
        if (input != nullptr) {
            PollCapture(*input, source, context.localization);
            ImGui::BeginDisabled(capturing);
            auto intent = view_.DrawPage(*input, context);
            ImGui::EndDisabled();
            request = ApplyIntent(std::move(intent), *input, source, context.localization);
        }
        if (!status_.empty()) {
            ImGui::Separator();
            ImGui::TextWrapped("%s", status_.c_str());
        }
        ImGui::EndChild();
        return request;
    }

    /** @copydoc InputMappingPresentation::CancelPresentation */
    void InputMappingPresentation::CancelPresentation() noexcept {
        capture_.reset();
        view_.CancelDrafts();
        checkedProfile_.reset();
        status_.clear();
    }

    /** @copydoc InputMappingPresentation::Detach */
    void InputMappingPresentation::Detach() noexcept {
        CancelPresentation();
        view_.ResetCaptureRange();
    }

    /** @copydoc InputMappingPresentation::StartCapture */
    void InputMappingPresentation::StartCapture(InputMappingCaptureRequest request, Input::InputRouter &input,
                                                const ILocalizationService &localization) {
        capture_.reset();
        std::string prompt = kInputMappingTextScope.Text(localization, "press_key");
        auto context = input.PushContext(Input::InputContextId{"editor.input_binding_capture"}, Input::InputContextKind::FocusedGuiWidget);
        auto capture = Input::InputBindingCapture::Create(input, context, request.action, request.rawAxisRange);
        if (capture.HasError()) {
            status_ = capture.ErrorValue().message;
            return;
        }
        capture_.emplace(Capture{std::move(context), std::move(capture).Value(), std::move(request.action), request.binding});
        status_ = std::move(prompt);
    }

    /** @copydoc InputMappingPresentation::PollCapture */
    void InputMappingPresentation::PollCapture(Input::InputRouter &input, const InputMappingProfileSource &source,
                                               const ILocalizationService &localization) {
        if (!capture_)
            return;
        // Raw capture bypasses ImGui buttons. Respect the host's disabled scope and other surfaces' pointer gestures.
        if ((ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled) ||
            (IsPointerGesture(input.Snapshot().pointer) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows))) {
            capture_.reset();
            status_.clear();
            return;
        }
        const auto result = capture_->capture.Poll(input, capture_->context);
        if (result.status == Input::BindingCaptureStatus::Pending)
            return;
        const auto finished = std::move(*capture_);
        capture_.reset();
        if (result.status == Input::BindingCaptureStatus::Captured) {
            const auto actions = input.Actions();
            const auto action = std::ranges::find(actions, finished.action, &Input::ActionDescriptor::id);
            if (action != actions.end())
                ApplyBindingChange(CapturedBindingChange(*action, input.Profile(), finished.binding, *result.binding), input, source,
                                   localization);
        } else if (result.status == Input::BindingCaptureStatus::NeedsAxisCalibration) {
            status_ = kInputMappingTextScope.Text(localization, "axis_calibration_required");
        } else {
            status_.clear();
        }
    }

    /** @copydoc InputMappingPresentation::ApplyBindingChange */
    void InputMappingPresentation::ApplyBindingChange(InputMappingBindingChange edit, Input::InputRouter &input,
                                                      const InputMappingProfileSource &source, const ILocalizationService &localization) {
        const auto paths = source.resolve(source.projectRoot);
        if (paths.HasError()) {
            status_ = paths.ErrorValue().message;
            return;
        }
        const auto scope = source.projectRoot.empty() ? Input::BindingProfileScope::EditorUser : Input::BindingProfileScope::ProjectUser;
        const auto applied = Input::CommitBindingProfileChange(input, paths.Value(), scope, std::move(edit.change));
        if (applied.HasError())
            status_ = applied.ErrorValue().message;
        else if (edit.showSuccess)
            status_ = kInputMappingTextScope.Text(localization, "binding_updated");
        else
            status_.clear();
    }

    /** @copydoc InputMappingPresentation::ApplyProfileAction */
    void InputMappingPresentation::ApplyProfileAction(const InputMappingProfileAction action, Input::InputRouter &input,
                                                      const InputMappingProfileSource &source, const ILocalizationService &localization) {
        const auto paths = source.resolve(source.projectRoot);
        if (paths.HasError()) {
            status_ = paths.ErrorValue().message;
            return;
        }
        if (action == InputMappingProfileAction::Reload) {
            const auto applied = input.ReloadProfile(paths.Value());
            status_ = applied.HasError() ? applied.ErrorValue().message : kInputMappingTextScope.Text(localization, "profile_loaded");
        } else {
            const auto checked = input.ValidateSavedProfile(paths.Value());
            checkedProfile_ = CheckedProfile{&input, input.RoutingState({}).configurationRevision};
            status_ = checked.HasError() ? checked.ErrorValue().message : SavedProfileStatus(checked.Value(), localization);
        }
    }

    /** @copydoc InputMappingPresentation::ApplyIntent */
    std::optional<GyroscopeBindingEditRequest> InputMappingPresentation::ApplyIntent(InputMappingIntent intent, Input::InputRouter &input,
                                                                                     const InputMappingProfileSource &source,
                                                                                     const ILocalizationService &localization) {
        if (checkedProfile_ && !std::holds_alternative<std::monostate>(intent)) {
            checkedProfile_.reset();
            status_.clear();
        }
        if (auto *gyro = std::get_if<GyroscopeBindingEditRequest>(&intent)) {
            capture_.reset();
            return std::move(*gyro);
        }
        std::visit([&]<typename Intent>(Intent &edit) {
            if constexpr (std::same_as<Intent, InputMappingCaptureRequest>) {
                StartCapture(std::move(edit), input, localization);
            } else if constexpr (std::same_as<Intent, InputMappingBindingChange>) {
                ApplyBindingChange(std::move(edit), input, source, localization);
            } else if constexpr (std::same_as<Intent, InputMappingKeyboardAssignment>) {
                input.AssignKeyboardMouse(edit.player);
            } else if constexpr (std::same_as<Intent, InputMappingGamepadAssignment>) {
                if (edit.player)
                    (void)input.AssignGamepad(*edit.player, edit.device);
                else
                    input.UnassignGamepad(edit.device);
            } else if constexpr (std::same_as<Intent, InputMappingAccessibilityEdit>) {
                const auto result =
                    ApplyBindingAccessibilityDraft(input, edit.action, edit.index, edit.configurationRevision, edit.baseline, edit.draft);
                if (result.HasError()) {
                    status_ = result.ErrorValue().message;
                } else {
                    view_.AccessibilityApplied();
                    status_ = kInputMappingTextScope.Text(localization, "accessibility.applied");
                }
            } else if constexpr (std::same_as<Intent, InputMappingProfileAction>) {
                ApplyProfileAction(edit, input, source, localization);
            }
        }, intent);
        return std::nullopt;
    }
}  // namespace Horo::Editor
