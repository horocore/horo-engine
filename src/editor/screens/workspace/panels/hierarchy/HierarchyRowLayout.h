#pragma once

#include <algorithm>
#include <cstdint>

namespace Horo::Editor {
    /** @brief Distance between adjacent tree guides in logical pixels. */
    inline constexpr float kHierarchyIndent = 8.0F;

    inline constexpr float kHierarchyInset = 7.0F;
    inline constexpr float kHierarchyChevronWidth = 13.0F;

    /** @brief Returns the unclipped center shared by expand arrows and descendant guides. */
    [[nodiscard]] constexpr float HierarchyChevronCenter(std::uint32_t depth, float scale) noexcept {
        return (kHierarchyInset + static_cast<float>(depth) * kHierarchyIndent + kHierarchyChevronWidth * 0.5F) * scale;
    }

    /** @brief One horizontal interval in a hierarchy row's local coordinate space. */
    struct HierarchyRowRange {
        float minimum{0.0F};
        float maximum{0.0F};

        /** @brief Returns the non-negative width of this interval. */
        [[nodiscard]] constexpr float Width() const noexcept {
            return maximum > minimum ? maximum - minimum : 0.0F;
        }
    };

    /** @brief DPI-scaled, non-overlapping horizontal layout for one hierarchy row. */
    struct HierarchyRowLayout {
        float height{0.0F};
        HierarchyRowRange row;
        HierarchyRowRange chevron;
        HierarchyRowRange typeIcon;
        HierarchyRowRange label;
        HierarchyRowRange actions;
        HierarchyRowRange visibilityAction;
        HierarchyRowRange lockAction;

        /** @brief Reports whether all row columns are ordered and contained by the row. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return height > 0.0F && row.minimum <= chevron.minimum && chevron.maximum <= typeIcon.minimum &&
                   typeIcon.maximum <= label.minimum && label.maximum <= actions.minimum && actions.minimum == visibilityAction.minimum &&
                   visibilityAction.maximum == lockAction.minimum && lockAction.maximum == actions.maximum &&
                   visibilityAction.Width() == lockAction.Width() && actions.maximum <= row.maximum;
        }
    };

    /**
     * @brief Calculates stable hierarchy columns for the current width, depth, UI scale, and reserved action width.
     * @param availableWidth Current hierarchy content width in logical pixels.
     * @param depth Visible tree depth of the row.
     * @param uiScale Active editor UI scale multiplier.
     * @param actionsWidth Width reserved for persistent or hover action icons.
     * @param leaf Place the object icon in the unused disclosure column.
     * @return Clamped layout whose label shrinks before icon columns overlap.
     */
    [[nodiscard]] inline HierarchyRowLayout CalculateHierarchyRowLayout(const float availableWidth, const std::uint32_t depth,
                                                                        const float uiScale, const float actionsWidth = 0.0F,
                                                                        const bool leaf = false) noexcept {
        const float scale = std::clamp(uiScale, 0.75F, 2.0F);
        const float width = std::max(1.0F, availableWidth);
        const float rightPadding = 7.0F * scale;
        const float indent = HierarchyChevronCenter(depth, scale) - kHierarchyChevronWidth * 0.5F * scale;
        const float chevronWidth = leaf ? 0.0F : kHierarchyChevronWidth * scale;
        const float chevronIconGap = (leaf ? 6.0F : 2.0F) * scale;
        const float iconWidth = 16.0F * scale;
        const float iconLabelGap = 3.0F * scale;
        const float clampedActionsWidth = std::clamp(actionsWidth, 0.0F, width);

        HierarchyRowLayout layout;
        layout.height = 22.0F * scale;
        layout.row = {0.0F, width};
        const float actionsMaximum = std::max(0.0F, width - rightPadding);
        layout.actions = {std::max(0.0F, actionsMaximum - clampedActionsWidth), actionsMaximum};
        const float actionColumnWidth = layout.actions.Width() * 0.5F;
        layout.visibilityAction = {layout.actions.minimum, layout.actions.minimum + actionColumnWidth};
        layout.lockAction = {layout.visibilityAction.maximum, layout.actions.maximum};
        layout.chevron.minimum = std::min(indent, layout.actions.minimum);
        layout.chevron.maximum = std::min(layout.chevron.minimum + chevronWidth, layout.actions.minimum);
        layout.typeIcon.minimum = std::min(layout.chevron.maximum + chevronIconGap, layout.actions.minimum);
        layout.typeIcon.maximum = std::min(layout.typeIcon.minimum + iconWidth, layout.actions.minimum);
        layout.label.minimum = std::min(layout.typeIcon.maximum + iconLabelGap, layout.actions.minimum);
        layout.label.maximum = layout.actions.minimum;
        return layout;
    }
}  // namespace Horo::Editor
