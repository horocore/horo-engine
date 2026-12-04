#pragma once

/** @file InputMappingView.h @brief Retained widget state and synchronous intents for Input Mapping. */

#include "GyroscopeBindingEditRequest.h"
#include "InputMappingAccessibility.h"

#include <span>
#include <variant>

namespace Horo::Editor {
    /** @brief Requests a focused capture for an existing slot or a new binding. */
    struct InputMappingCaptureRequest final {
        Input::ActionId action;
        std::optional<std::size_t> binding;
        Input::RawAxisCaptureRange rawAxisRange;
    };

    /** @brief A complete replacement inventory used by the canonical profile transaction. */
    struct InputMappingBindingChange final {
        Input::BindingOverride change;
        bool showSuccess; /**< Show the localized confirmation for a discrete edit. */
    };

    /** @brief Keyboard/mouse assignment, including an explicit unassignment. */
    struct InputMappingKeyboardAssignment final {
        std::optional<Input::PlayerId> player;
    };

    /** @brief Player assignment for an exact gamepad incarnation. */
    struct InputMappingGamepadAssignment final {
        Input::GamepadDeviceId device;
        std::optional<Input::PlayerId> player;
    };

    /** @brief Exact identity and detached text draft for an inline accessibility edit. */
    struct InputMappingAccessibilityEdit final {
        Input::ActionId action;
        std::size_t index;
        std::uint64_t configurationRevision;
        Input::InputBinding baseline;
        BindingAccessibilityEditorDraft draft;
    };

    /** @brief Saved profile gestures use the same path resolution as binding persistence. */
    enum class InputMappingProfileAction : std::uint8_t {
        CheckSaved,
        Reload
    };

    using InputMappingIntent =
        std::variant<std::monostate, InputMappingCaptureRequest, InputMappingBindingChange, InputMappingKeyboardAssignment,
                     InputMappingGamepadAssignment, InputMappingAccessibilityEdit, InputMappingProfileAction, GyroscopeBindingEditRequest>;

    /** @brief Borrowed inventory for one Actions page draw. */
    struct InputMappingActionMap final {
        std::span<const Input::ActionDescriptor> actions;
        const Input::InputBindingProfile &profile;
        std::uint64_t configurationRevision;
        bool hasRawAxes;
    };

    /** @brief Draws observed motion availability and the assigned player for one gamepad.
     * @param gamepad Committed facts for the exact controller. @param player Canonical assignment during this draw.
     * @param context Localized shared controls. @return Any explicit assignment gesture for this controller.
     * @pre Caller has an active ImGui window.
     */
    [[nodiscard]] std::optional<InputMappingGamepadAssignment> DrawInputDeviceCard(const Input::GamepadState &gamepad,
                                                                                   std::optional<Input::PlayerId> player,
                                                                                   const EditorGuiContext &context);

    /** @brief Draws Input Mapping pages without mutating their borrowed Input data. */
    class InputMappingView final {
    public:
        /** @brief Draws the page picker in the current window. @param width Available width. @param context Frame services. */
        void DrawPagePicker(float width, const EditorGuiContext &context);
        /** @brief Draws the active page and emits one synchronous gesture.
         * @param input Read-only source of committed snapshots, effective bindings and player assignments.
         * @param context Frame services. @return Owned typed intent, if an edit was requested.
         */
        [[nodiscard]] InputMappingIntent DrawPage(const Input::InputRouter &input, const EditorGuiContext &context);
        /** @brief Withdraws edits belonging to the current presentation while retaining page and range selection. */
        void CancelDrafts() noexcept;
        /** @brief Resets the explicit raw capture range on detach. */
        void ResetCaptureRange() noexcept;
        /** @brief Retires the inline accessibility draft after the Input owner accepted it. */
        void AccessibilityApplied() noexcept;

    private:
        enum class Page : std::uint8_t {
            Actions,
            Devices,
            Profiles
        };

        [[nodiscard]] InputMappingIntent DrawActions(const InputMappingActionMap &map, const EditorGuiContext &context);
        void DrawActionTable(const InputMappingActionMap &map, const EditorGuiContext &context);
        [[nodiscard]] InputMappingIntent DrawSelectedAction(const Input::ActionDescriptor &action, const InputMappingActionMap &map,
                                                            const EditorGuiContext &context);
        /** @brief Returns true for a completed edit or a newly opened draft that takes over the current row. */
        [[nodiscard]] bool DrawBinding(const Input::ActionDescriptor &action, std::span<const Input::InputBinding> bindings,
                                       std::size_t index, std::uint64_t revision, const EditorGuiContext &context,
                                       InputMappingIntent &intent);
        [[nodiscard]] std::optional<InputMappingBindingChange> DrawBindingDeadzone(const Input::ActionId &action,
                                                                                   std::span<const Input::InputBinding> bindings,
                                                                                   std::size_t index, const EditorGuiContext &context);
        [[nodiscard]] std::optional<InputMappingAccessibilityEdit> DrawAccessibilityControls(const Input::ActionDescriptor &action,
                                                                                             std::span<const Input::InputBinding> bindings,
                                                                                             std::uint64_t revision,
                                                                                             const EditorGuiContext &context);
        void DrawRawAxisRange(const EditorGuiContext &context);

        Page page_{Page::Actions};
        std::size_t selectedAction_{};
        std::optional<Input::ActionId> displayedAction_;
        std::optional<std::pair<std::size_t, float>> deadzoneDraft_;
        std::optional<InputMappingAccessibilityEdit> accessibility_;
        Input::RawAxisCaptureRange rawAxisRange_{Input::RawAxisCaptureRange::Centered};
    };
}  // namespace Horo::Editor
