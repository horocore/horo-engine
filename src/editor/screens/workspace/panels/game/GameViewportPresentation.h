#pragma once

/** @file GameViewportPresentation.h @brief Backend-neutral frame policy for the Editor Game viewport. */

#include "EditorPlayState.h"

#include <cstdint>
#include <string_view>

namespace Horo::Editor {
    /** @brief Frame data supplied by the existing Play and viewport owners. */
    struct GameViewportFrame final {
        EditorPlayState state{EditorPlayState::Idle};
        EditorPlayViewSource source{EditorPlayViewSource::AuthoredCamera};
        bool simulatorAvailable{};
        bool hasRenderer{};
        bool hasTexture{};
    };

    /** @brief Determines whether a texture can be drawn and whether renderer readiness must be checked. */
    enum class GameViewportImageRoute {
        Hidden,
        NeedsReadyRenderer,
        SelectedXr
    };

    /** @brief Pixel extent to request from the viewport renderer. */
    struct GameViewportPixelExtent final {
        std::uint32_t width{};
        std::uint32_t height{};
        bool operator==(const GameViewportPixelExtent &) const noexcept = default;
    };

    /** @brief Classifies the frame without querying or selecting a renderer.
     * @param frame Current Play state and texture admission. @return How the existing renderer may be used. */
    [[nodiscard]] GameViewportImageRoute ResolveGameViewportImage(const GameViewportFrame &frame) noexcept;

    /** @brief Selects the existing localized Game placeholder. @param source Selected Play source. @return Catalog key. */
    [[nodiscard]] std::string_view GameViewportPlaceholder(EditorPlayViewSource source) noexcept;

    /** @brief Converts the available logical viewport size using the host framebuffer scale.
     * @param width Logical viewport width. @param height Logical viewport height.
     * @param scaleX Horizontal framebuffer scale. @param scaleY Vertical framebuffer scale.
     * @return Drawable pixel extent, or an empty extent when either axis is unavailable or unrepresentable. */
    [[nodiscard]] GameViewportPixelExtent RequestGameViewportPixels(float width, float height, float scaleX, float scaleY) noexcept;
}  // namespace Horo::Editor
