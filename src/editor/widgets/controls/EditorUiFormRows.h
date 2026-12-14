#pragma once

/** @file EditorUiFormRows.h @brief Responsive form combinations shared by Editor feature targets. */

#include "Horo/Editor/EditorUiComponents.h"

namespace Horo::Editor::Ui {
    /** @brief Places a text field beside a non-editable suffix such as a file extension. */
    struct InputTextSuffixProps {
        const char *id{};       /**< Stable editable field identity. */
        const char *suffixId{}; /**< Stable suffix surface identity. */
        std::string_view suffix;
        InputTextOptions input{};        /**< Field behavior and style. The row resolves its width. */
        float suffixPadding{12.0F};      /**< Horizontal suffix padding in logical units. */
        float minimumInputWidth{120.0F}; /**< Wrap below this logical width when the suffix is present. */
        std::optional<float> spacing{};  /**< Horizontal gap in logical units, or the current style gap. */
    };

    /**
     * @brief Draws an expanding field with an intrinsic suffix. The suffix wraps below the field when space is limited.
     * @param props Field, suffix, and layout options. @param value Mutable input data.
     * @param maximumBytes Input byte limit. @param fonts Borrowed editor typography.
     * @return True when the text field reports an edit or submission.
     */
    [[nodiscard]] bool InputTextWithSuffix(const InputTextSuffixProps &props, std::string &value, std::size_t maximumBytes,
                                           const Theme::Fonts &fonts);

    /** @brief Places read-only text beside an action sized to its label. */
    struct ReadOnlyTextActionProps {
        const char *id{}; /**< Stable text surface identity. */
        std::string_view text;
        const char *actionLabel{}; /**< Visible button label with an optional ImGui identity suffix. */
        bool actionEnabled{true};
        ComponentSize componentSize{ComponentSize::Medium};
        float padding{12.0F};           /**< Horizontal text padding in logical units. */
        float minimumTextWidth{130.0F}; /**< Wrap the action below this logical width. */
        float spacing{10.0F};           /**< Horizontal gap in logical units. */
    };

    /**
     * @brief Draws an expanding read-only text cell with a secondary action, wrapping the action when needed.
     * @param props Text, action and layout options. @param fonts Borrowed editor typography.
     * @return True when the enabled action was activated.
     */
    [[nodiscard]] bool ReadOnlyTextWithAction(const ReadOnlyTextActionProps &props, const Theme::Fonts &fonts);

    /**
     * @brief Draws an action aligned to the end of the available row and constrained to its width.
     * @param props Shared button label, geometry and style.
     * @return True when the enabled button was activated.
     */
    [[nodiscard]] bool EndAlignedButton(const ButtonProps &props);
}  // namespace Horo::Editor::Ui
