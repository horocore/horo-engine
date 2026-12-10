#pragma once

/** @file ViewportSurfacePresentation.h @brief Frame-scoped drawing and input admission for the Scene viewport. */

#include "ViewportSceneReviewDecision.h"

#include <cstddef>
#include <cstdint>
#include <imgui.h>
#include <optional>

namespace Horo::Render {
    struct RenderLight;
}

namespace Horo::Editor {
    class IEditorViewportSurface;
    class ILocalizationService;
    struct AgentSceneReviewView;
    struct ViewportSceneReviewScrollState;

    namespace Theme {
        struct Fonts;
    }

    /** @brief Visible Scene surface in logical ImGui pixels. */
    struct ViewportSurfaceLayout final {
        ImVec2 origin{};
        float width{};
        float height{};
    };

    /** @brief Scene content remaining after the review prompt and the decision selected by that prompt. */
    struct ViewportSurfaceFrame final {
        ViewportSurfaceLayout layout;
        std::optional<AgentSceneReviewDecision> reviewDecision;
    };

    /** @brief Owns the Scene viewport's ImGui child for one synchronous draw. */
    class ViewportSurfaceScope final {
    public:
        /** @brief Opens the viewport child in the current window. @param size Child size in logical pixels. */
        explicit ViewportSurfaceScope(ImVec2 size);

        /** @brief Closes the child and restores the parent window's style. */
        ~ViewportSurfaceScope();

        ViewportSurfaceScope(const ViewportSurfaceScope &) = delete;
        ViewportSurfaceScope &operator=(const ViewportSurfaceScope &) = delete;

        /** @brief Draws an optional review and measures the surface below it.
         * @param review Current validated review, borrowed for this call.
         * @param scrollState Presentation state owned by the viewport across draws.
         * @param fonts Borrowed fonts for the current frame.
         * @param localization Borrowed localization catalog for the current frame.
         * @return Logical content bounds and the detached review decision.
         */
        [[nodiscard]] ViewportSurfaceFrame BeginContent(const AgentSceneReviewView *review, ViewportSceneReviewScrollState &scrollState,
                                                        const Theme::Fonts &fonts, const ILocalizationService &localization) const;

    private:
        ImVec2 size_;
    };

    /** @brief Framebuffer dimensions to request from the bound viewport renderer. */
    struct ViewportSurfacePixelExtent final {
        std::uint32_t width{};
        std::uint32_t height{};
    };

    /** @brief Computes the requested framebuffer extent before the adapter reads its current texture.
     * @param size Surface size in logical pixels.
     * @param framebufferScale Conversion factors for the current ImGui viewport.
     * @return Pixel extent, or a zero extent when either axis is unavailable or unrepresentable.
     */
    [[nodiscard]] ViewportSurfacePixelExtent ResolveViewportSurfaceExtent(ImVec2 size, ImVec2 framebufferScale) noexcept;

    /** @brief Borrowed logical GUI texture binding and normalized coordinates for one draw. */
    struct ViewportSurfaceImage final {
        std::uintptr_t textureId{};
        float u0{};
        float v0{};
        float u1{1.0F};
        float v1{1.0F};
    };

    /** @brief Draws the bound image or the standard Scene placeholder.
     * @param drawList Borrowed draw list for the current frame.
     * @param layout Visible logical bounds.
     * @param image Borrowed GUI texture binding from the active adapter.
     * @param rendererReady Current readiness of the already bound renderer.
     * @return Whether the image was admitted for drawing.
     */
    [[nodiscard]] bool DrawViewportSurface(ImDrawList &drawList, const ViewportSurfaceLayout &layout, const ViewportSurfaceImage &image,
                                           bool rendererReady);

    /** @brief Requests the current Scene presentation and draws the available viewport image.
     * @param drawList Borrowed draw list for the current frame.
     * @param layout Visible logical bounds.
     * @param framebufferScale Conversion factors for that viewport.
     * @param surface Bound presentation owner, or null when unavailable.
     * @param gridVisible Whether to request the editor grid.
     * @param selectedLight Current world-space light to visualize, or null to clear the visualization.
     * @return Whether a ready image was drawn.
     */
    [[nodiscard]] bool DrawBoundViewportSurface(ImDrawList &drawList, const ViewportSurfaceLayout &layout, ImVec2 framebufferScale,
                                                IEditorViewportSurface *surface, bool gridVisible,
                                                const Render::RenderLight *selectedLight);

    /** @brief Current pointer ownership relevant to the surface underneath viewport controls. */
    struct ViewportSurfaceInputState final {
        std::size_t objectCount{};
        bool navigationCapturesPointer{};
        bool ownsCapture{};
        bool inputEligible{};
    };

    /** @brief Admission and hover facts for viewport tools input. */
    struct ViewportSurfaceInput final {
        bool interactive{};
        bool hovered{};
    };

    /** @brief Registers the viewport pointer surface outside chrome or during owned capture.
     * @param layout Visible logical bounds.
     * @param state Current host admission and overlay capture facts.
     * @param localization Borrowed localization used to measure the footer.
     * @return Whether the pointer surface exists and is eligible for hover in this frame.
     */
    [[nodiscard]] ViewportSurfaceInput PrepareViewportSurfaceInput(const ViewportSurfaceLayout &layout,
                                                                   const ViewportSurfaceInputState &state,
                                                                   const ILocalizationService &localization);
}  // namespace Horo::Editor
