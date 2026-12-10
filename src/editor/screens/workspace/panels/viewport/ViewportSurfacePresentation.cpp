#include "ViewportSurfacePresentation.h"

#include "ViewportOverlay.h"
#include "ViewportSceneReview.h"
#include "editor/renderer/EditorViewportSurface.h"

#include <algorithm>
#include <limits>

namespace Horo::Editor {
    namespace {
        /** @brief Converts a positive logical axis without narrowing an out-of-range value. */
        std::uint32_t ToFramebufferAxis(const float extent, const float scale) noexcept {
            const double pixels = std::max(1.0F, extent * scale);
            if (pixels > static_cast<double>(std::numeric_limits<std::uint32_t>::max()))
                return 0;
            return static_cast<std::uint32_t>(pixels);
        }
    }  // namespace

    /** @copydoc ViewportSurfaceScope::ViewportSurfaceScope */
    ViewportSurfaceScope::ViewportSurfaceScope(const ImVec2 size) : size_(size) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
        ImGui::BeginChild("##Content", size_, false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);
    }

    /** @copydoc ViewportSurfaceScope::~ViewportSurfaceScope */
    ViewportSurfaceScope::~ViewportSurfaceScope() {
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    /** @copydoc ViewportSurfaceScope::BeginContent */
    ViewportSurfaceFrame ViewportSurfaceScope::BeginContent(const AgentSceneReviewView *review, ViewportSceneReviewScrollState &scrollState,
                                                            const Theme::Fonts &fonts, const ILocalizationService &localization) const {
        std::optional<AgentSceneReviewDecision> decision;
        if (review)
            decision = DrawViewportSceneReview(*review, scrollState, fonts, localization);
        return {.layout = {.origin = ImGui::GetCursorScreenPos(),
                           .width = size_.x,
                           .height = review ? std::max(0.0F, ImGui::GetContentRegionAvail().y) : size_.y},
                .reviewDecision = decision};
    }

    /** @copydoc ResolveViewportSurfaceExtent */
    ViewportSurfacePixelExtent ResolveViewportSurfaceExtent(const ImVec2 size, const ImVec2 framebufferScale) noexcept {
        if (!(size.x > 0.0F && size.y > 0.0F && framebufferScale.x > 0.0F && framebufferScale.y > 0.0F))
            return {};
        const auto width = ToFramebufferAxis(size.x, framebufferScale.x);
        const auto height = ToFramebufferAxis(size.y, framebufferScale.y);
        if (width == 0 || height == 0)
            return {};
        return {width, height};
    }

    /** @copydoc DrawViewportSurface */
    bool DrawViewportSurface(ImDrawList &drawList, const ViewportSurfaceLayout &layout, const ViewportSurfaceImage &image,
                             const bool rendererReady) {
        const auto &[origin, width, height] = layout;
        if (!(rendererReady && image.textureId != 0)) {
            DrawViewportPlaceholder(drawList, origin, {width, height});
            return false;
        }
        drawList.AddImage(static_cast<ImTextureID>(image.textureId), origin, {origin.x + width, origin.y + height}, {image.u0, image.v0},
                          {image.u1, image.v1});
        return true;
    }

    /** @copydoc DrawBoundViewportSurface */
    bool DrawBoundViewportSurface(ImDrawList &drawList, const ViewportSurfaceLayout &layout, const ImVec2 framebufferScale,
                                  IEditorViewportSurface *surface, const bool gridVisible, const Render::RenderLight *selectedLight) {
        if (!surface)
            return DrawViewportSurface(drawList, layout, {}, false);
        const auto extent = ResolveViewportSurfaceExtent({layout.width, layout.height}, framebufferScale);
        surface->RequestExtent({extent.width, extent.height});
        surface->RequestGrid({.visible = gridVisible});
        surface->RequestLightVisualizer({.selectedLight = selectedLight ? std::optional{*selectedLight} : std::nullopt});
        const auto texture = surface->TextureView();
        return DrawViewportSurface(drawList, layout, {texture.textureId, texture.u0, texture.v0, texture.u1, texture.v1},
                                   surface->IsReady());
    }

    /** @copydoc PrepareViewportSurfaceInput */
    ViewportSurfaceInput PrepareViewportSurfaceInput(const ViewportSurfaceLayout &layout, const ViewportSurfaceInputState &state,
                                                     const ILocalizationService &localization) {
        const auto &[origin, width, height] = layout;
        const ImVec2 pointer = ImGui::GetMousePos();
        const auto statusRow = ResolveViewportStatusRow(origin, {width, height}, state.objectCount, localization);
        const bool pointerOverStatus =
            pointer.y >= statusRow.objectsPosition.y && pointer.y <= statusRow.objectsPosition.y + statusRow.height;
        const bool pointerOverControls = state.navigationCapturesPointer || pointerOverStatus ||
                                         (pointer.y >= origin.y && pointer.y <= ResolveViewportToolbar(origin, {width, height}).bottom);
        if (pointerOverControls && !state.ownsCapture)
            return {};
        ImGui::SetCursorScreenPos(origin);
        ImGui::InvisibleButton("##ViewportSurface", {width, height},
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        return {.interactive = true, .hovered = state.inputEligible && ImGui::IsItemHovered()};
    }
}  // namespace Horo::Editor
