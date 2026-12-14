#include "TerrainViewportProjection.h"

#include "editor/renderer/EditorViewportProjection.h"

#include <algorithm>
#include <cmath>

namespace Horo::Editor {
    namespace {
        /** @brief Require a complete raster and an equally sized hole channel when present. */
        bool ValidSource(const Terrain::TerrainCanonicalSource &source) {
            return source.width >= 2 && source.height >= 2 && source.heightsMeters.size() == std::uint64_t{source.width} * source.height &&
                   (source.holes.empty() || source.holes.size() == source.heightsMeters.size());
        }

        /** @brief Limit preview sampling to the admitted raster. */
        bool ValidPosition(const Terrain::TerrainCanonicalSource &source, double x, double z) {
            if (!ValidSource(source))
                return false;
            return std::isfinite(x) && std::isfinite(z) && x >= 0 && z >= 0 && x <= source.width - 1 && z <= source.height - 1;
        }

        /** @brief A hole at any corner hides the cell in the visible preview. */
        bool VisibleCell(const Terrain::TerrainCanonicalSource &source, std::size_t index) {
            if (source.holes.empty())
                return true;
            return source.holes[index] == 0 && source.holes[index + 1] == 0 && source.holes[index + source.width] == 0 &&
                   source.holes[index + source.width + 1] == 0;
        }
    }  // namespace

    /** @copydoc FrameTerrainPreview */
    Result<void> FrameTerrainPreview(EditorViewportCamera &camera, const Terrain::TerrainCanonicalSource &source) {
        if (!ValidSource(source))
            return Result<void>::Failure(MakeError(Terrain::TerrainSourceErrors::InvalidDimensions));
        const auto [minimum, maximum] = std::ranges::minmax_element(source.heightsMeters);
        const double x = (source.width - 1) * source.coordinates.spacingX;
        const double z = (source.height - 1) * source.coordinates.spacingZ;
        const double y = (double(*minimum) + double(*maximum)) * 0.5;
        const double extent = std::max({x, z, double(*maximum) - double(*minimum), 1.0});
        if (!std::isfinite(extent) || extent > 8192 || std::abs(y) > 8192)
            return Result<void>::Failure(MakeError(Terrain::TerrainSourceErrors::PrecisionLost));
        camera.target = {static_cast<float>(x * 0.5), static_cast<float>(y), static_cast<float>(z * 0.5)};
        camera.position =
            camera.target + Math::Vec3{static_cast<float>(extent * 0.7), static_cast<float>(extent), static_cast<float>(extent * 0.7)};
        camera.up = {0, 1, 0};
        camera.nearPlane = 0.05F;
        camera.farPlane = static_cast<float>(extent * 8 + 100);
        camera.orthographicHeight = static_cast<float>(extent * 1.5);
        return Result<void>::Success();
    }

    /** @copydoc SampleTerrainPreview */
    std::optional<Math::Vec3> SampleTerrainPreview(const Terrain::TerrainCanonicalSource &source, double x, double z,
                                                   TerrainSurfacePickMode mode) {
        if (!ValidPosition(source, x, z))
            return {};
        const auto ix = static_cast<std::uint32_t>(std::min(std::floor(x), double(source.width - 2)));
        const auto iz = static_cast<std::uint32_t>(std::min(std::floor(z), double(source.height - 2)));
        const auto index = std::size_t(iz) * source.width + ix;
        if (mode == TerrainSurfacePickMode::VisibleSurface && !VisibleCell(source, index))
            return {};
        const double u = x - ix;
        const double v = z - iz;
        const double a = source.heightsMeters[index];
        const double b = source.heightsMeters[index + 1];
        const double c = source.heightsMeters[index + source.width];
        const double d = source.heightsMeters[index + source.width + 1];
        const double height = u + v <= 1 ? a + (b - a) * u + (c - a) * v : d + (c - d) * (1 - u) + (b - d) * (1 - v);
        Math::Vec3 point{static_cast<float>(x * source.coordinates.spacingX), static_cast<float>(height),
                         static_cast<float>(z * source.coordinates.spacingZ)};
        return Math::IsFinite(point) ? std::optional{point} : std::nullopt;
    }

    /** @copydoc ProjectTerrainPreview */
    std::optional<Math::Vec2> ProjectTerrainPreview(const EditorViewportCamera &camera, const Math::Transform &datasetToViewport,
                                                    Math::Vec3 point, float aspect, Math::ClipDepthRange depth) {
        const auto matrix = datasetToViewport.TryToMatrix();
        if (matrix.HasError())
            return {};
        const auto world = Math::TryTransformPoint(matrix.Value(), point);
        if (world.HasError())
            return {};
        const auto projected = ProjectEditorViewportPoint(camera, world.Value(), aspect, depth);
        if (projected.HasError() || !projected.Value())
            return {};
        return projected.Value()->viewportPosition;
    }
}  // namespace Horo::Editor
