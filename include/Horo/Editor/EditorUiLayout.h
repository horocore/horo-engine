#pragma once

/** @file EditorUiLayout.h @brief Shared layout regions for feature views in the Editor. */

#include <imgui.h>
#include <optional>

namespace Horo::Editor::Ui {
    /** @brief Resolves a logical layout dimension using the active UI scale.
     * @param value Unscaled logical UI value. @return Display-scaled value. */
    [[nodiscard]] float ScaledLayoutValue(float value) noexcept;

    /** @brief Vertical scrollbar policy for a content region. */
    enum class ContentRegionScroll {
        Automatic,
        AlwaysVertical,
        Disabled,
    };

    /** @brief Defines one scrollable layout region in resolved UI units. */
    struct ContentRegionProps {
        const char *id{};                   /**< Stable ID scoped to the current view. */
        ImVec2 size{};                      /**< Zero on an axis fills its available space. */
        ImVec2 padding{};                   /**< Horizontal and vertical insets applied by the region. */
        std::optional<ImVec4> background{}; /**< Uses the active child surface color when empty. */
        ContentRegionScroll scroll{ContentRegionScroll::Automatic};
        bool autoHeight{}; /**< Size the region to its content when size.y is zero. */
    };

    /** @brief Owns the child window and its style for one lexical scope. */
    class ScopedContentRegion final {
    public:
        /** @brief Opens the region in the current window. @param props Resolved layout and appearance. */
        explicit ScopedContentRegion(const ContentRegionProps &props);
        /** @brief Closes the region and restores the parent style and window. */
        ~ScopedContentRegion();

        ScopedContentRegion(const ScopedContentRegion &) = delete;
        ScopedContentRegion &operator=(const ScopedContentRegion &) = delete;

        /** @brief Indicates whether the child needs content this frame. @return False when fully clipped. */
        [[nodiscard]] bool IsVisible() const noexcept {
            return visible_;
        }

    private:
        bool customBackground_{};
        bool visible_{};
    };
}  // namespace Horo::Editor::Ui
