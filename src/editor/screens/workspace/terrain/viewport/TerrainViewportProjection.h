#pragma once
/** @file TerrainViewportProjection.h @brief Private source geometry projection shared by terrain and foliage authoring overlays. */
#include "TerrainViewportPicking.h"
#include "editor/core/project_model/EditorViewportCamera.h"

#include <optional>

namespace Horo::Editor {
    /**
     * @brief Frame one canonical raster in an isolated first-sample-origin preview.
     * @param camera Camera to update while retaining its projection mode and vertical field of view.
     * @param source Validated source raster to frame.
     * @return Success or a typed shape or precision failure leaving the camera untouched.
     */
    [[nodiscard]] Result<void> FrameTerrainPreview(EditorViewportCamera &camera, const Terrain::TerrainCanonicalSource &source);

    /** @brief Sample the actual canonical triangle, with explicit retained-heightfield restoration mode. */
    [[nodiscard]] std::optional<Math::Vec3> SampleTerrainPreview(const Terrain::TerrainCanonicalSource &source, double x, double z,
                                                                 TerrainSurfacePickMode mode = TerrainSurfacePickMode::VisibleSurface);

    /**
     * @brief Project one source-local point through the exact terrain preview camera.
     * @param camera Current preview camera.
     * @param datasetToViewport Placement of the first-sample-origin raster in the camera's scene.
     * @param point Point in source-local meters.
     * @param aspect Positive viewport width-to-height ratio.
     * @param depth Consuming viewport's clip-depth convention.
     * @return Top-left-origin normalized viewport coordinates or no value for an invalid or depth-clipped projection.
     */
    [[nodiscard]] std::optional<Math::Vec2> ProjectTerrainPreview(const EditorViewportCamera &camera,
                                                                  const Math::Transform &datasetToViewport, Math::Vec3 point, float aspect,
                                                                  Math::ClipDepthRange depth);
}  // namespace Horo::Editor
