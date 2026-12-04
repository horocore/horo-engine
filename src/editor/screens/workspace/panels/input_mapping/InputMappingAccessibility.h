#pragma once

/** @file InputMappingAccessibility.h @brief Inline accessibility editing over canonical Input binding policy. */

#include "Horo/Runtime/Input.h"

#include <array>

namespace Horo::Editor {
    struct EditorGuiContext;

    /** @brief Editable exact millisecond fields for one binding; retains invalid intermediate text until explicitly applied. */
    struct BindingAccessibilityEditorDraft final {
        bool toggle{}, stickyModifiers{}, repeat{};
        std::array<char, 12> holdMilliseconds{};
        std::array<char, 12> repeatDelayMilliseconds{};
        std::array<char, 12> repeatIntervalMilliseconds{};

        /** @brief Copies policy into exact decimal milliseconds without losing microsecond precision.
         * @param policy Current validated binding policy. @return Independent editable draft.
         */
        [[nodiscard]] static BindingAccessibilityEditorDraft FromPolicy(const Input::BindingAccessibilityPolicy &policy) noexcept;
        /** @brief Parses entire millisecond fields, accepting a dot or comma and at most three fractional digits.
         * @return Validated typed policy, or InvalidPolicy without changing the editable draft.
         */
        [[nodiscard]] Result<Input::BindingAccessibilityPolicy> Evaluate() const;
    };

    /** @brief Applies a revision-fenced draft through the existing complete-profile validator.
     * @param router Authoritative action/profile owner. @param action Exact typed action identity.
     * @param bindingIndex Selected effective binding. @param expectedRevision Exact router configuration used to create this draft.
     * @param expected Original binding used to create this draft. @param draft Editable desired policy.
     * @return Original validation error or stale-draft failure; rejection leaves the profile unchanged.
     */
    [[nodiscard]] Result<void> ApplyBindingAccessibilityDraft(Input::InputRouter &router, const Input::ActionId &action,
                                                              std::size_t bindingIndex, std::uint64_t expectedRevision,
                                                              const Input::InputBinding &expected,
                                                              const BindingAccessibilityEditorDraft &draft);

    /** @brief Explicit user intent from the inline binding draft. */
    enum class BindingAccessibilityDraftCommand : std::uint8_t {
        None,
        Apply,
        Cancel
    };

    /** @brief Draws the shared-controls draft with localized units and complete invalid intermediate text.
     * @param draft Mutable property-edit draft. @param context Current frame's localization, theme and typography.
     * @return Explicit apply/cancel intent; invalid fields disable Apply.
     * @pre Caller supplies the owning action/binding ImGui ID scope when rendering multiple or replacement drafts.
     */
    [[nodiscard]] BindingAccessibilityDraftCommand DrawBindingAccessibilityDraft(BindingAccessibilityEditorDraft &draft,
                                                                                 const EditorGuiContext &context);
}  // namespace Horo::Editor
