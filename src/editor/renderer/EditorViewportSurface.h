#pragma once

/** @file EditorViewportSurface.h @brief Renderer presentation capabilities borrowed by Editor workspace panels. */

#include "EditorViewportTextureView.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/Runtime/Render/RenderLight.h"

#include <cstdint>
#include <optional>

namespace Horo::Accessibility {
    struct ColorblindSettings;
}

namespace Horo::Editor {
    /** @brief Physical-pixel extent requested by the Editor viewport. */
    struct EditorViewportExtent {
        std::uint32_t width{0};
        std::uint32_t height{0};

        /** @brief Reports whether the extent can back a render target. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return width > 0 && height > 0;
        }

        [[nodiscard]] constexpr bool operator==(const EditorViewportExtent &) const noexcept = default;
    };

    /** @brief Per-frame editor grid presentation options requested by the viewport panel. */
    struct EditorViewportGridOptions {
        bool visible{true};
        float targetMinorSpacingPixels{48.0F};
        float targetLineWidthPixels{1.5F};
    };

    /** @brief Selected Light influence visualizer requested by the viewport panel. */
    struct EditorViewportLightVisualizerOptions {
        std::optional<Render::RenderLight> selectedLight;
    };

    /** @brief Requests presentation from the active viewport owner and borrows its current GUI image. */
    class IEditorViewportSurface {
    public:
        virtual ~IEditorViewportSurface() = default;

        /** @brief Records the desired target extent for the next resource boundary.
         * @param extent Physical-pixel extent or an invalid extent when the panel cannot render.
         */
        virtual void RequestExtent(EditorViewportExtent extent) noexcept = 0;

        /** @brief Records world-grid presentation for the current frame. @param options Desired grid. */
        virtual void RequestGrid(const EditorViewportGridOptions &options) noexcept = 0;

        /** @brief Records the selected light for the next pass. @param options Light or no selection. */
        virtual void RequestLightVisualizer(const EditorViewportLightVisualizerOptions &options) noexcept = 0;

        /** @brief Returns the clip-depth convention used by the active viewport projection. */
        [[nodiscard]] virtual Math::ClipDepthRange ClipDepthRange() const noexcept = 0;

        /** @brief Returns the matching GUI bridge texture view and its orientation. */
        [[nodiscard]] virtual EditorViewportTextureView TextureView() const noexcept = 0;

        /** @brief Reports whether a complete viewport image is available for presentation. */
        [[nodiscard]] virtual bool IsReady() const noexcept = 0;

        /** @brief Selects a transient display-linear accessibility transform for the next frame.
         * @param preview Desired preview settings or no override to restore the admitted output transform.
         * @return Success or the reason the preview could not be applied.
         */
        [[nodiscard]] virtual Result<void> RequestColorAccessibilityPreview(
            const std::optional<Accessibility::ColorblindSettings> &preview) = 0;
    };
}  // namespace Horo::Editor
