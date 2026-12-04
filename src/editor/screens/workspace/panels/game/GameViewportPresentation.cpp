#include "GameViewportPresentation.h"

#include <algorithm>
#include <limits>

namespace Horo::Editor {
    namespace {
        /** @brief Converts one drawable axis without narrowing an out-of-range value. */
        std::uint32_t PixelAxis(float extent, float scale) noexcept {
            const double pixels = std::max(1.0F, extent * scale);
            if (pixels > static_cast<double>(std::numeric_limits<std::uint32_t>::max()))
                return 0;
            return static_cast<std::uint32_t>(pixels);
        }
    }  // namespace

    /** @copydoc ResolveGameViewportImage */
    GameViewportImageRoute ResolveGameViewportImage(const GameViewportFrame &frame) noexcept {
        const bool active = frame.state == EditorPlayState::Playing || frame.state == EditorPlayState::Paused;
        if (!active || !frame.hasRenderer || !frame.hasTexture)
            return GameViewportImageRoute::Hidden;
        if (frame.source == EditorPlayViewSource::Simulator && !frame.simulatorAvailable)
            return GameViewportImageRoute::Hidden;
        return frame.source == EditorPlayViewSource::SelectedXr ? GameViewportImageRoute::SelectedXr
                                                                : GameViewportImageRoute::NeedsReadyRenderer;
    }

    /** @copydoc GameViewportPlaceholder */
    std::string_view GameViewportPlaceholder(EditorPlayViewSource source) noexcept {
        return source == EditorPlayViewSource::Simulator ? "simulator_unavailable" : "idle";
    }

    /** @copydoc RequestGameViewportPixels */
    GameViewportPixelExtent RequestGameViewportPixels(float width, float height, float scaleX, float scaleY) noexcept {
        if (!(width > 0.0F && height > 0.0F))
            return {};
        const auto pixelWidth = PixelAxis(width, scaleX);
        const auto pixelHeight = PixelAxis(height, scaleY);
        if (pixelWidth == 0 || pixelHeight == 0)
            return {};
        return {pixelWidth, pixelHeight};
    }
}  // namespace Horo::Editor
