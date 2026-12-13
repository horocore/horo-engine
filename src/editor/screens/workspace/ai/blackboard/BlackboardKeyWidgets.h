#pragma once

/** @file BlackboardKeyWidgets.h @brief Shared scoped fields for authored Blackboard keys. */

#include "Horo/AI/BlackboardSchema.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace Horo::Editor {
    class ILocalizationService;

    namespace Theme {
        struct Fonts;
    }

    /** @brief Presentation services shared by the schema document and its creation dialog. */
    struct BlackboardFieldControls final {
        const ILocalizationService &localization;
        const Theme::Fonts &fonts;
        bool &textInputOwned;

        /** @brief Resolves a label in the Blackboard localization scope. */
        [[nodiscard]] const std::string &Text(const char *key) const;

        /** @brief Wraps an authored value within the available field width. */
        void Label(std::string_view text) const;

        /** @brief Wraps a localized caption within the available field width. */
        void Caption(const char *key) const;

        /** @brief Edits bounded text and retains active keyboard ownership even if no value changed.
         * @return True when the text is submitted with Enter.
         */
        bool Input(const char *id, std::string &value, std::size_t capacity) const;

        /** @brief Draws the shared Blackboard action control. @return True when activated. */
        bool Button(const char *key, bool enabled = true) const;
    };

    /** @brief Draws typed descriptor and default fields for an authored key.
     * @param fields The current theme, localization, and keyboard ownership latch.
     * @param key Draft descriptor to update when editing is allowed.
     * @param numericDefault Uncommitted text, retained until a valid default is submitted.
     * @param coordinateDefault Uncommitted millimeter fields for a coordinate default or item.
     * @param collectionDefaultItem Selected active item index, or empty to append an item.
     * @param editable Whether typed controls may change the draft.
     */
    void DrawBlackboardKeyFields(const BlackboardFieldControls &fields, AI::BlackboardKeyDescriptor &key, std::string &numericDefault,
                                 std::array<std::string, 3> &coordinateDefault, std::optional<std::size_t> &collectionDefaultItem,
                                 bool editable);
}  // namespace Horo::Editor
