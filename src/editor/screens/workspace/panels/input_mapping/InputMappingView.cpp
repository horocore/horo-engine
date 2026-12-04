#include "InputMappingView.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "InputMappingBindings.h"
#include "InputMappingIdentity.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Resolves a label from the Input Mapping catalog. */
        const std::string &Text(const EditorGuiContext &context, const std::string_view key) {
            return kInputMappingTextScope.Text(context.localization, key);
        }

        /** @brief Draws an Input Mapping secondary action with the shared control. */
        bool SecondaryButton(const EditorGuiContext &context, const std::string_view key) {
            return Ui::Button(
                {.label = Text(context, key).c_str(), .variant = Ui::ButtonVariant::Secondary, .font = context.theme.fonts.sans});
        }

        /** @brief Converts the typed action shape to its catalog entry. */
        const char *ValueTypeLocalizationKey(const Input::ActionValueType type) noexcept {
            using enum Input::ActionValueType;

            switch (type) {
                case Digital:
                    return "type.digital";
                case Axis1D:
                    return "type.axis_1d";
                case Axis2D:
                    return "type.axis_2d";
            }
            return "type.unknown";
        }

        enum class PlayerAssignmentLayout {
            Property,
            Stacked
        };

        /** @brief Preserves externally assigned IDs beyond the four selectable player slots. */
        bool DrawPlayerAssignment(const char *id, std::optional<Input::PlayerId> &player, const EditorGuiContext &context,
                                  const PlayerAssignmentLayout layout) {
            const auto &unassigned = Text(context, "unassigned");
            std::array<char, 12> external{};
            const std::array<const char *, 6> items{unassigned.c_str(), "1", "2", "3", "4", external.data()};
            const bool custom = player && *player >= 4;
            const int count = custom ? 6 : 5;
            if (custom)
                (void)std::to_chars(external.data(), external.data() + external.size() - 1, static_cast<unsigned>(*player) + 1);
            int selected = player ? (custom ? 5 : static_cast<int>(*player) + 1) : 0;
            const auto &label = Text(context, "player");
            bool changed{};
            if (layout == PlayerAssignmentLayout::Stacked) {
                ImGui::TextWrapped("%s", label.c_str());
                ImGui::SetNextItemWidth(std::max(1.0F, ImGui::GetContentRegionAvail().x));
                changed = Ui::ComboControl(id, &selected, items.data(), count, context.theme.fonts);
            } else {
                changed = Ui::DrawComboPropRow(label.c_str(), id, selected, std::span(items).first(static_cast<std::size_t>(count)),
                                               context.theme.fonts);
            }
            if (!changed || selected >= 5)
                return false;
            player = selected == 0 ? std::nullopt : std::optional{static_cast<Input::PlayerId>(selected - 1)};
            return true;
        }

        /** @brief Maps committed sensor availability to a display label. */
        const char *GyroscopeAvailabilityKey(const Input::SensorAvailability availability) noexcept {
            using enum Input::SensorAvailability;
            switch (availability) {
                case Unsupported:
                    return "gyro.availability_unsupported";
                case Disabled:
                    return "gyro.availability_disabled";
                case PermissionRequired:
                    return "gyro.availability_permission_required";
                case Suspended:
                    return "gyro.availability_suspended";
                case AwaitingSample:
                    return "gyro.availability_awaiting_sample";
                case NativeFailure:
                    return "gyro.availability_native_failure";
                case Available:
                    return "gyro.availability_available";
            }
            return "gyro.availability_unknown";
        }

        /** @brief Uses the full device incarnation so replacement controllers receive fresh ImGui state. */
        std::array<char, 48> DeviceCardId(const Input::GamepadDeviceId device) noexcept {
            std::array<char, 48> id{};
            const auto slot = std::to_chars(id.data(), id.data() + id.size(), device.slot);
            *slot.ptr = ':';
            const auto generation = std::to_chars(slot.ptr + 1, id.data() + id.size() - 1, device.sessionGeneration);
            *generation.ptr = '\0';
            return id;
        }

        /** @brief Draws player assignment controls from the committed snapshot and read-only assignment lookup. */
        InputMappingIntent DrawDevices(const Input::InputRouter &input, const EditorGuiContext &context) {
            InputMappingIntent intent;
            {
                Ui::ScopedCard card("keyboard-mouse", {0.0F, 0.0F}, Theme::Layout::CardPad, Theme::Layout::CardPad, Theme::Bg2(), true);
                ImGui::TextWrapped("%s", Text(context, "keyboard_mouse").c_str());
                auto player = input.PlayerForKeyboardMouse();
                if (DrawPlayerAssignment("##KeyboardPlayer", player, context, PlayerAssignmentLayout::Property))
                    intent = InputMappingKeyboardAssignment{player};
            }
            const auto &gamepads = input.Snapshot().gamepads;
            if (gamepads.empty())
                ImGui::TextUnformatted(Text(context, "no_devices").c_str());
            for (const Input::GamepadState &gamepad : gamepads)
                if (auto assignment = DrawInputDeviceCard(gamepad, input.PlayerForGamepad(gamepad.id), context))
                    intent = *assignment;
            return intent;
        }

        /** @brief Draws the active profile and emits explicit commands for inspecting or reloading saved layers. */
        InputMappingIntent DrawProfiles(const Input::InputBindingProfile &profile, const EditorGuiContext &context) {
            ImGui::TextWrapped("%s: %s", Text(context, "active_profile").c_str(), profile.profileId.c_str());
            ImGui::TextWrapped("%s", Text(context, "automatic_project_profile").c_str());
            const bool check = Ui::Button({.label = Text(context, "check_saved_profile").c_str(),
                                           .variant = Ui::ButtonVariant::Secondary,
                                           .font = context.theme.fonts.sans,
                                           .style = {.width = Ui::StyleWidth::FillAvailable}});
            if (SecondaryButton(context, "reload_profile"))
                return InputMappingProfileAction::Reload;
            if (check)
                return InputMappingProfileAction::CheckSaved;
            return {};
        }

        /** @brief Returns a replacement inventory only when a composite direction or component changed. */
        std::optional<InputMappingBindingChange> DrawBindingDirection(const Input::ActionDescriptor &action,
                                                                      const std::span<const Input::InputBinding> bindings,
                                                                      const std::size_t index, const EditorGuiContext &context) {
            if (action.valueType == Input::ActionValueType::Digital)
                return std::nullopt;
            const auto &binding = bindings[index];
            int component = binding.component;
            int direction = binding.scale < 0.0F ? 1 : 0;
            const std::array<const char *, 2> components{"X", "Y"};
            const std::array directions{Text(context, "positive").c_str(), Text(context, "negative").c_str()};
            const bool changedComponent =
                action.valueType == Input::ActionValueType::Axis2D &&
                Ui::DrawComboPropRow(Text(context, "component").c_str(), "##Component", component, components, context.theme.fonts);
            const bool changedDirection =
                Ui::DrawComboPropRow(Text(context, "direction").c_str(), "##Direction", direction, directions, context.theme.fonts);
            if (!changedComponent && !changedDirection)
                return std::nullopt;
            Input::BindingOverride change{action.id, {bindings.begin(), bindings.end()}};
            auto &updated = change.bindings[index];
            updated.component = static_cast<std::uint8_t>(component);
            updated.scale = direction == 1 ? -std::abs(binding.scale) : std::abs(binding.scale);
            return InputMappingBindingChange{std::move(change), true};
        }
    }  // namespace

    /** @copydoc DrawInputDeviceCard */
    std::optional<InputMappingGamepadAssignment> DrawInputDeviceCard(const Input::GamepadState &gamepad,
                                                                     std::optional<Input::PlayerId> player,
                                                                     const EditorGuiContext &context) {
        const auto id = DeviceCardId(gamepad.id);
        Ui::ScopedCard card(id.data(), {0.0F, 0.0F}, Theme::Layout::CardPad, Theme::Layout::CardPad, Theme::Bg2(), true);
        ImGui::TextWrapped("%s", gamepad.name.c_str());
        ImGui::TextWrapped("%s %u / %s %llu", Text(context, "slot").c_str(), gamepad.id.slot, Text(context, "generation").c_str(),
                           static_cast<unsigned long long>(gamepad.id.sessionGeneration));
        ImGui::TextWrapped("%s: %s", Text(context, "gyro.status").c_str(),
                           Text(context, GyroscopeAvailabilityKey(gamepad.gyroscope.availability)).c_str());
        if (DrawPlayerAssignment("Player", player, context, PlayerAssignmentLayout::Stacked))
            return InputMappingGamepadAssignment{gamepad.id, player};
        return std::nullopt;
    }

    /** @copydoc InputMappingView::DrawPagePicker */
    void InputMappingView::DrawPagePicker(const float width, const EditorGuiContext &context) {
        const std::array labels{Text(context, "actions").c_str(), Text(context, "devices").c_str(), Text(context, "profiles").c_str()};
        auto selected = static_cast<int>(page_);
        ImGui::SetNextItemWidth(std::max(1.0F, std::min(width, ImGui::GetContentRegionAvail().x)));
        if (Ui::ComboControl("##InputMappingPage", &selected, labels.data(), static_cast<int>(labels.size()), context.theme.fonts,
                             {.componentSize = Ui::ComponentSize::Medium}))
            page_ = static_cast<Page>(selected);
    }

    /** @copydoc InputMappingView::DrawPage */
    InputMappingIntent InputMappingView::DrawPage(const Input::InputRouter &input, const EditorGuiContext &context) {
        if (page_ == Page::Devices)
            return DrawDevices(input, context);
        if (page_ == Page::Profiles)
            return DrawProfiles(input.Profile(), context);
        const bool hasRawAxes = std::ranges::any_of(input.Snapshot().gamepads, [](const Input::GamepadState &gamepad) {
            return !gamepad.rawAxes.empty();
        });
        return DrawActions({input.Actions(), input.Profile(), input.RoutingState({}).configurationRevision, hasRawAxes}, context);
    }

    /** @copydoc InputMappingView::CancelDrafts */
    void InputMappingView::CancelDrafts() noexcept {
        deadzoneDraft_.reset();
        accessibility_.reset();
    }

    /** @copydoc InputMappingView::ResetCaptureRange */
    void InputMappingView::ResetCaptureRange() noexcept {
        rawAxisRange_ = Input::RawAxisCaptureRange::Centered;
    }

    /** @copydoc InputMappingView::AccessibilityApplied */
    void InputMappingView::AccessibilityApplied() noexcept {
        accessibility_.reset();
    }

    /** @copydoc InputMappingView::DrawActions */
    InputMappingIntent InputMappingView::DrawActions(const InputMappingActionMap &map, const EditorGuiContext &context) {
        if (map.actions.empty()) {
            ImGui::TextUnformatted(Text(context, "no_actions").c_str());
            return {};
        }
        selectedAction_ = std::min(selectedAction_, map.actions.size() - 1);
        DrawActionTable(map, context);
        return DrawSelectedAction(map.actions[selectedAction_], map, context);
    }

    /** @copydoc InputMappingView::DrawActionTable */
    void InputMappingView::DrawActionTable(const InputMappingActionMap &map, const EditorGuiContext &context) {
        if (!ImGui::BeginTable("##ActionMap", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp))
            return;
        ImGui::TableSetupColumn(Text(context, "action").c_str());
        ImGui::TableSetupColumn(Text(context, "type").c_str());
        ImGui::TableSetupColumn(Text(context, "bindings").c_str());
        ImGui::TableSetupColumn(Text(context, "status").c_str());
        ImGui::TableHeadersRow();
        for (std::size_t index = 0; index < map.actions.size(); ++index) {
            const auto &action = map.actions[index];
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            if (ImGui::Selectable(action.id.Value().c_str(), selectedAction_ == index, ImGuiSelectableFlags_SpanAllColumns,
                                  {std::max(1.0F, ImGui::GetContentRegionAvail().x), 0.0F})) {
                if (selectedAction_ != index)
                    deadzoneDraft_.reset();
                accessibility_.reset();
                selectedAction_ = index;
            }
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(Text(context, ValueTypeLocalizationKey(action.valueType)).c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::Text("%zu", EffectiveInputBindings(action, map.profile).size());
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(Text(context, action.required ? "required" : "optional").c_str());
        }
        ImGui::EndTable();
    }

    /** @copydoc InputMappingView::DrawSelectedAction */
    InputMappingIntent InputMappingView::DrawSelectedAction(const Input::ActionDescriptor &action, const InputMappingActionMap &map,
                                                            const EditorGuiContext &context) {
        if (displayedAction_ != action.id) {
            CancelDrafts();
            displayedAction_ = action.id;
        }
        ImGui::Separator();
        ImGui::TextWrapped("%s", action.id.Value().c_str());
        if (map.hasRawAxes)
            DrawRawAxisRange(context);
        const auto &bindings = EffectiveInputBindings(action, map.profile);
        InputMappingIntent intent;
        for (std::size_t index = 0; index < bindings.size(); ++index) {
            const auto label = Ui::ShortcutLabel(bindings[index]);
            ImGui::BulletText("%s", label.c_str());
            ImGui::PushID(static_cast<int>(index));
            const bool stop = DrawBinding(action, bindings, index, map.configurationRevision, context, intent);
            ImGui::PopID();
            if (stop)
                return intent;
        }
        if (SecondaryButton(context, "add_binding"))
            intent = InputMappingCaptureRequest{action.id, std::nullopt, rawAxisRange_};
        if (auto edit = DrawAccessibilityControls(action, bindings, map.configurationRevision, context))
            return std::move(*edit);
        if (action.valueType != Input::ActionValueType::Digital && SecondaryButton(context, "gyro.add"))
            return GyroscopeBindingEditRequest{action.id, map.configurationRevision, {}};
        return intent;
    }

    /** @copydoc InputMappingView::DrawBinding */
    bool InputMappingView::DrawBinding(const Input::ActionDescriptor &action, const std::span<const Input::InputBinding> bindings,
                                       const std::size_t index, const std::uint64_t revision, const EditorGuiContext &context,
                                       InputMappingIntent &intent) {
        if (auto change = DrawBindingDirection(action, bindings, index, context)) {
            intent = std::move(*change);
            return true;
        }
        if (SecondaryButton(context, "rebind"))
            intent = InputMappingCaptureRequest{action.id, index, rawAxisRange_};
        if (SecondaryButton(context, "remove_binding")) {
            Input::BindingOverride change{action.id, {bindings.begin(), bindings.end()}};
            change.bindings.erase(change.bindings.begin() + static_cast<std::ptrdiff_t>(index));
            intent = InputMappingBindingChange{std::move(change), true};
            CancelDrafts();
            return true;
        }
        if (auto change = DrawBindingDeadzone(action.id, bindings, index, context)) {
            intent = std::move(*change);
            return true;
        }
        const auto &binding = bindings[index];
        if (binding.kind == Input::BindingControlKind::GyroscopeAxis && SecondaryButton(context, "gyro.edit")) {
            intent = GyroscopeBindingEditRequest{action.id, revision, GyroscopeBindingReplacement{index, binding}};
            return true;
        }
        if (action.valueType == Input::ActionValueType::Digital && SecondaryButton(context, "accessibility.edit")) {
            accessibility_ = InputMappingAccessibilityEdit{action.id, index, revision, binding,
                                                           BindingAccessibilityEditorDraft::FromPolicy(binding.accessibility)};
            return true;
        }
        return false;
    }

    /** @copydoc InputMappingView::DrawBindingDeadzone */
    std::optional<InputMappingBindingChange> InputMappingView::DrawBindingDeadzone(const Input::ActionId &action,
                                                                                   const std::span<const Input::InputBinding> bindings,
                                                                                   const std::size_t index,
                                                                                   const EditorGuiContext &context) {
        const auto &binding = bindings[index];
        if (binding.kind != Input::BindingControlKind::GamepadAxis && binding.kind != Input::BindingControlKind::RawGamepadAxis)
            return std::nullopt;
        float deadzone = deadzoneDraft_ && deadzoneDraft_->first == index ? deadzoneDraft_->second : binding.deadzone;
        const auto edit = Ui::DrawFloatPropRow(Text(context, "deadzone").c_str(), "##Deadzone", deadzone, context.theme.fonts,
                                               {.speed = 0.01F, .minimum = 0.0F, .maximum = 0.95F});
        if (edit.changed)
            deadzoneDraft_ = std::pair{index, deadzone};
        if (!edit.committed || !deadzoneDraft_ || deadzoneDraft_->first != index)
            return std::nullopt;
        Input::BindingOverride change{action, {bindings.begin(), bindings.end()}};
        change.bindings[index].deadzone = deadzoneDraft_->second;
        CancelDrafts();
        return InputMappingBindingChange{std::move(change), false};
    }

    /** @copydoc InputMappingView::DrawAccessibilityControls */
    std::optional<InputMappingAccessibilityEdit> InputMappingView::DrawAccessibilityControls(
        const Input::ActionDescriptor &action, const std::span<const Input::InputBinding> bindings, const std::uint64_t revision,
        const EditorGuiContext &context) {
        if (!accessibility_ || accessibility_->action != action.id || action.valueType != Input::ActionValueType::Digital) {
            accessibility_.reset();
            return std::nullopt;
        }
        auto &edit = *accessibility_;
        if (revision != edit.configurationRevision || edit.index >= bindings.size() || bindings[edit.index] != edit.baseline) {
            accessibility_.reset();
            ImGui::TextWrapped("%s", Text(context, "accessibility.stale").c_str());
            return std::nullopt;
        }
        ImGui::PushID(action.id.Value().c_str());
        ImGui::PushID(static_cast<int>(edit.index));
        const auto command = DrawBindingAccessibilityDraft(edit.draft, context);
        ImGui::PopID();
        ImGui::PopID();
        if (command == BindingAccessibilityDraftCommand::Apply)
            return edit;
        if (command == BindingAccessibilityDraftCommand::Cancel)
            accessibility_.reset();
        return std::nullopt;
    }

    /** @copydoc InputMappingView::DrawRawAxisRange */
    void InputMappingView::DrawRawAxisRange(const EditorGuiContext &context) {
        ImGui::TextWrapped("%s", Text(context, "raw_axis_range").c_str());
        const std::array labels{Text(context, "raw_axis_centered").c_str(), Text(context, "raw_axis_trigger").c_str(),
                                Text(context, "raw_axis_inverted_trigger").c_str()};
        auto selected = static_cast<int>(rawAxisRange_);
        ImGui::SetNextItemWidth(std::max(1.0F, ImGui::GetContentRegionAvail().x));
        if (Ui::ComboControl("##RawAxisRange", &selected, labels.data(), static_cast<int>(labels.size()), context.theme.fonts,
                             {.componentSize = Ui::ComponentSize::Medium}))
            rawAxisRange_ = static_cast<Input::RawAxisCaptureRange>(selected);
    }
}  // namespace Horo::Editor
