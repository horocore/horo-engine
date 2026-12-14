#pragma once

/** @file EditorUiDockLayout.h @brief Shared Editor dock tab strip and content bounds. */

#include "Horo/Editor/EditorUiLayout.h"

#include <cstdint>
#include <span>

namespace Horo::Editor::Theme {
    struct Fonts;
}

namespace Horo::Editor::Ui {
    /** @brief Typography and border treatment for a dock tab strip. */
    enum class DockTabStyle : std::uint8_t {
        Default,
        GlobalDock
    };

    /**
     * @brief Draws a horizontal editor dock tab strip.
     * @param tabs Localized visible tab labels in display order.
     * @param activeTab Zero-based active tab index.
     * @param fonts Editor font handles valid for this component call.
     * @param height Exact strip height.
     * @param style Semantic visual role for typography and border tokens.
     * @return The activated tab index, or @p activeTab when no tab was pressed.
     */
    int DrawDockTabs(std::span<const char *const> tabs, int activeTab, const Theme::Fonts &fonts, float height = 26.0F,
                     DockTabStyle style = DockTabStyle::Default);

    /** @brief Draws the bottom dock tab strip and opens the content area beneath it. */
    class ScopedGlobalDockRegion final {
    public:
        /**
         * @brief Composes the bottom dock at the current cursor position.
         * @param tabs Localized pane labels in display order.
         * @param activeTab Zero-based active pane index.
         * @param size Bounds supplied by the dock host.
         * @param fonts Borrowed fonts used to draw tab labels.
         */
        ScopedGlobalDockRegion(std::span<const char *const> tabs, int activeTab, ImVec2 size, const Theme::Fonts &fonts);

        /** @brief Returns the index after handling this frame's tab input. */
        [[nodiscard]] int ActiveTab() const noexcept {
            return activeTab_;
        }

        /** @brief Returns the screen position of the dock content cursor. */
        [[nodiscard]] ImVec2 ContentOrigin() const noexcept;
        /** @brief Returns the resolved width available to the active pane. */
        [[nodiscard]] float ContentWidth() const noexcept;

    private:
        int activeTab_{};
        ScopedContentRegion content_;
    };
}  // namespace Horo::Editor::Ui
