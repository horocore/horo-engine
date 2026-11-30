#pragma once

/** @file EditorViewportProjection.h @brief Camera-only projection and picking-ray math. */

#include "Horo/Foundation/Result.h"
#include "Horo/Math/SceneMath.h"
#include "editor/core/project_model/EditorViewportCamera.h"

#include <optional>

namespace Horo::Editor {
    /** @brief One visible world point projected to top-left-origin normalized viewport coordinates. */
    struct EditorViewportPointProjection {
        Math::Vec2 viewportPosition{};
        float ndcDepth{0.0F};
    };

    /** @brief Builds the validated view-projection matrix for one editor camera. */
    [[nodiscard]] Result<Math::Mat4> BuildEditorViewportViewProjection(const EditorViewportCamera &camera, float aspect,
                                                                       Math::ClipDepthRange depthRange) noexcept;

    /**
     * @brief Projects a world point through the canonical editor camera contract.
     * @param camera Valid editor viewport camera.
     * @param worldPoint Finite point in scene space.
     * @param aspect Positive finite viewport width-to-height ratio.
     * @param depthRange Explicit consuming-backend clip-depth convention.
     * @return A visible top-left-origin normalized projection, empty when behind the view origin or outside the depth interval, or a typed
     * math failure.
     */
    [[nodiscard]] Result<std::optional<EditorViewportPointProjection>> ProjectEditorViewportPoint(const EditorViewportCamera &camera,
                                                                                                  Math::Vec3 worldPoint, float aspect,
                                                                                                  Math::ClipDepthRange depthRange) noexcept;

    /**
     * @brief Maps a normalized viewport projection to finite top-left-origin pixel coordinates.
     * @param projection Finite normalized viewport projection.
     * @param origin Finite top-left viewport origin in pixels.
     * @param extent Positive finite viewport extent in pixels.
     * @return Mapped pixel coordinates or a typed coordinate failure.
     */
    [[nodiscard]] Result<Math::Vec2> MapEditorViewportPointToPixels(const EditorViewportPointProjection &projection, Math::Vec2 origin,
                                                                    Math::Vec2 extent) noexcept;

    /** @brief Builds a world-space ray from top-left-origin normalized viewport coordinates and an explicit clip-depth range. */
    [[nodiscard]] Result<Math::Ray> BuildEditorViewportRay(const EditorViewportCamera &camera, float normalizedX, float normalizedY,
                                                           float aspect, Math::ClipDepthRange depthRange) noexcept;
}  // namespace Horo::Editor
