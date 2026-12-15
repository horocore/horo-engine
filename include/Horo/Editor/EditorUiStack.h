#pragma once

/** @file EditorUiStack.h @brief Responsive vertical layout for Editor forms and panels. */

#include "Horo/Editor/EditorUiLayout.h"

#include <optional>

namespace Horo::Editor::Ui {
    /** @brief Places a width-limited vertical stack inside the available horizontal space. */
    enum class StackAlignment {
        Start,
        Center
    };

    /** @brief Configures vertical layout and its optional viewport. */
    struct VerticalStackProps {
        const char *id{};               /**< Stable ID scoped to the current view. */
        ImVec2 padding{};               /**< Insets in logical UI units. */
        std::optional<float> spacing{}; /**< Gap in logical UI units. Uses the current style when empty. */
        StackAlignment alignment{StackAlignment::Start};
        float maxWidth{};       /**< Logical width limit. Zero fills available width. */
        float viewportHeight{}; /**< Positive resolved height from the host. Takes precedence over fillHeight. */
        std::optional<ImVec4> background{};
        bool fillHeight{}; /**< Use the remaining host height and scroll when content overflows. */
    };

    namespace LayoutDetail {
        /** @brief Positions a stack and resolves its content region. @param props Stack configuration.
         * @return Child region settings for the available space. */
        [[nodiscard]] ContentRegionProps PlaceVerticalStack(const VerticalStackProps &props);

        /** @brief Groups a stack item and supplies its default control width and trailing gap. */
        class ScopedStackItem final {
        public:
            /** @brief Begins an item group. @param spacing Gap following the item. */
            explicit ScopedStackItem(float spacing);
            /** @brief Ends the item group and restores item spacing. */
            ~ScopedStackItem();

            ScopedStackItem(const ScopedStackItem &) = delete;
            ScopedStackItem &operator=(const ScopedStackItem &) = delete;

        private:
            float spacing_{};
        };
    }  // namespace LayoutDetail

    /**
     * @brief Draws items in order, with shared padding, alignment and gaps.
     * @details Controls that use the current item width fill the available content width.
     * A control may still override its own width.
     * @param props Stack layout and appearance.
     * @param items Callable draw functions. Each may draw a control or group of controls.
     */
    template <typename... Items> void VerticalStack(const VerticalStackProps &props, const Items &...items) {
        const ScopedContentRegion region(LayoutDetail::PlaceVerticalStack(props));
        if (!region.IsVisible())
            return;

        const float spacing = props.spacing ? ScaledLayoutValue(*props.spacing) : ImGui::GetStyle().ItemSpacing.y;
        const auto drawItem = [spacing](const auto &draw) {
            const LayoutDetail::ScopedStackItem item(spacing);
            draw();
        };
        (drawItem(items), ...);
    }
}  // namespace Horo::Editor::Ui
