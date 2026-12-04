#pragma once

/** @file UiAccessibilityTypes.h @brief Shared control semantics independent of UI layout and publication. */

#include <cmath>
#include <compare>
#include <cstdint>
#include <string_view>

namespace Horo::Runtime::Ui {
    inline constexpr std::uint32_t CurrentUiAccessibilitySchemaVersion = 1;
    inline constexpr std::uint32_t NoUiAccessibilityIndex = static_cast<std::uint32_t>(-1);

    /** @brief Closed role vocabulary shared by core and contributed controls. */
    enum class UiAccessibilityRole : std::uint8_t {
        Application,
        Window,
        Screen,
        Dialog,
        Alert,
        Group,
        Heading,
        StaticText,
        Button,
        Toggle,
        Checkbox,
        CheckBox = Checkbox,
        Radio,
        Slider,
        TextField,
        TextInput = TextField,
        Link,
        Image,
        Progress,
        ProgressBar = Progress,
        List,
        ListItem,
        Menu,
        MenuItem,
        Tab,
        TabItem,
        Tree,
        TreeItem,
        Table,
        Row,
        Cell,
        ScrollView,
    };

    /** @brief Closed text provenance; localization is resolved before Runtime UI publication. */
    enum class UiAccessibilityTextSource : std::uint8_t {
        ResolvedMessage,
        UserContent,
    };

    /** @brief Closed semantic state flags validated against the node role and value model. */
    enum class UiAccessibilityStateFlag : std::uint32_t {
        None = 0,
        Disabled = 1U << 0U,
        Focusable = 1U << 1U,
        Focused = 1U << 2U,
        Checked = 1U << 3U,
        Pressed = 1U << 4U,
        Selected = 1U << 5U,
        Expanded = 1U << 6U,
        ReadOnly = 1U << 7U,
        Editable = 1U << 8U,
        Required = 1U << 9U,
        Invalid = 1U << 10U,
        Busy = 1U << 11U,
        Modal = 1U << 12U,
        MultiSelectable = 1U << 13U,
        Visited = 1U << 14U,
        HasPopup = 1U << 15U,
    };
    using UiAccessibilityStateMask = std::uint32_t;

    /** @brief Combines two accessibility state flags without introducing untyped bitfields. */
    [[nodiscard]] constexpr UiAccessibilityStateMask operator|(UiAccessibilityStateFlag left, UiAccessibilityStateFlag right) noexcept {
        return static_cast<UiAccessibilityStateMask>(left) | static_cast<UiAccessibilityStateMask>(right);
    }

    /** @brief Combines an existing state mask with one accessibility state flag. */
    [[nodiscard]] constexpr UiAccessibilityStateMask operator|(UiAccessibilityStateMask left, UiAccessibilityStateFlag right) noexcept {
        return left | static_cast<UiAccessibilityStateMask>(right);
    }

    /** @brief Owned typed state mask with role-validation helpers. */
    struct UiAccessibilityState final {
        UiAccessibilityStateMask flags{};

        constexpr UiAccessibilityState() noexcept = default;

        constexpr UiAccessibilityState(const UiAccessibilityStateFlag flag) noexcept : flags(static_cast<UiAccessibilityStateMask>(flag)) {}

        constexpr UiAccessibilityState(const UiAccessibilityStateMask value) noexcept : flags(value) {}

        /** @brief Checks one state bit. @param flag Flag to inspect. @return Whether the flag is present. */
        [[nodiscard]] constexpr bool Has(const UiAccessibilityStateFlag flag) const noexcept {
            return (flags & static_cast<UiAccessibilityStateMask>(flag)) != 0;
        }

        /** @brief Checks that no future/unknown state bit is present. @return Whether the mask is schema-valid. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return (flags & ~static_cast<UiAccessibilityStateMask>(0xFFFFU)) == 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const UiAccessibilityState &) const noexcept = default;
    };

    /** @brief Bounded text supplied to a semantic projection; the snapshot copies it into owned storage. */
    struct UiAccessibilityTextInput final {
        std::string_view text;
        UiAccessibilityTextSource source{UiAccessibilityTextSource::ResolvedMessage};
    };

    /** @brief Owned text range in an immutable semantic snapshot. */
    struct UiAccessibilityTextRef final {
        std::uint32_t offset{NoUiAccessibilityIndex};
        std::uint32_t size{};
        UiAccessibilityTextSource source{UiAccessibilityTextSource::ResolvedMessage};

        /** @brief Checks whether this reference names text. @return False for an absent optional field. */
        [[nodiscard]] constexpr bool IsPresent() const noexcept {
            return offset != NoUiAccessibilityIndex;
        }

        [[nodiscard]] constexpr auto operator<=>(const UiAccessibilityTextRef &) const noexcept = default;
    };

    /** @brief Closed typed value vocabulary for node values and action arguments. */
    enum class UiAccessibilityValueKind : std::uint8_t {
        None,
        Boolean,
        Integer,
        Number,
        Text,
    };

    /** @brief Checks whether a value kind is in the published control vocabulary. */
    [[nodiscard]] constexpr bool IsKnownUiAccessibilityValueKind(const UiAccessibilityValueKind kind) noexcept {
        switch (kind) {
            case UiAccessibilityValueKind::None:
            case UiAccessibilityValueKind::Boolean:
            case UiAccessibilityValueKind::Integer:
            case UiAccessibilityValueKind::Number:
            case UiAccessibilityValueKind::Text:
                return true;
        }
        return false;
    }

    /** @brief Borrowed typed value used in a candidate projection or action request. */
    struct UiAccessibilityValueInput final {
        UiAccessibilityValueKind kind{UiAccessibilityValueKind::None};
        bool boolean{};
        std::int64_t integer{};
        double number{};
        UiAccessibilityTextInput text;
    };

    /** @brief Owned typed value stored in an immutable semantic snapshot. */
    struct UiAccessibilityValue final {
        UiAccessibilityValueKind kind{UiAccessibilityValueKind::None};
        bool boolean{};
        std::int64_t integer{};
        double number{};
        UiAccessibilityTextRef text;

        /** @brief Checks the scalar representation; text-reference bounds are checked by the owning snapshot. */
        [[nodiscard]] bool IsValid() const noexcept {
            if (!IsKnownUiAccessibilityValueKind(kind))
                return false;
            if (kind == UiAccessibilityValueKind::Number)
                return std::isfinite(number);
            if (kind == UiAccessibilityValueKind::Text)
                return text.IsPresent();
            return true;
        }
    };
}  // namespace Horo::Runtime::Ui
