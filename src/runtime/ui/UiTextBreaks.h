#pragma once

namespace Horo::Runtime::Ui::TextDetail {
    /** @brief Recognizes mandatory Unicode line breaks for both editing and shaping.
     * @param scalar One decoded Unicode scalar.
     * @return True for LF, VT, FF, CR, NEL, line separator or paragraph separator.
     */
    [[nodiscard]] constexpr bool IsMandatoryBreak(const char32_t scalar) noexcept {
        return (scalar >= U'\n' && scalar <= U'\r') || scalar == 0x85 || scalar == 0x2028 || scalar == 0x2029;
    }
}  // namespace Horo::Runtime::Ui::TextDetail
