#include "EditorViewportGridGeometry.h"

#include <algorithm>
#include <cmath>

namespace Horo::Editor {
    namespace {
        constexpr float RegularGridTone = 0.158F;
        constexpr float AxisGridTone = 0.30F;
        constexpr std::size_t VerticesPerStroke = 6;
        constexpr std::size_t MaximumHalfLineCount = (ViewportGridGeometry::MaxRegularVertices / (VerticesPerStroke * 2) - 1) / 2;

        [[nodiscard]] float RoundedSpacingAtLeast(const float requested) noexcept {
            const float exponent = std::floor(std::log10(requested));
            const float scale = std::pow(10.0F, exponent);
            const float normalized = requested / scale;
            float step = 10.0F;
            if (normalized <= 1.0F)
                step = 1.0F;
            else if (normalized <= 2.0F)
                step = 2.0F;
            else if (normalized <= 5.0F)
                step = 5.0F;
            return step * scale;
        }

        [[nodiscard]] float AdaptiveSpacing(const float visibleHeight, const float viewportHeightPixels,
                                            const float targetSpacingPixels) noexcept {
            return RoundedSpacingAtLeast(visibleHeight * targetSpacingPixels / viewportHeightPixels);
        }

        template <std::size_t Capacity>
        [[nodiscard]] bool AppendLine(std::array<Math::Vec3, Capacity> &positions, std::size_t &count, const Math::Vec3 start,
                                      const Math::Vec3 end) noexcept {
            if (count + 2 > positions.size())
                return false;
            positions[count++] = start;
            positions[count++] = end;
            return true;
        }

        [[nodiscard]] bool IsAxisCoordinate(const float coordinate, const float spacing) noexcept {
            return std::fabs(coordinate) <= spacing * 0.0001F;
        }

        /** @brief Camera-facing ribbon scale in world units per unit of view depth, or constant for orthographic views. */
        struct GridStroke {
            Math::Vec3 eye;
            Math::Vec3 forward;
            float halfWidth;
            float nearPlane;
            bool perspective;
        };

        /** @brief Clips before widening so a stroke crossing the eye cannot fold onto itself. */
        [[nodiscard]] bool AppendStroke(std::array<Math::Vec3, ViewportGridGeometry::MaxRegularVertices> &positions, std::size_t &count,
                                        Math::Vec3 start, Math::Vec3 end, const GridStroke &stroke) noexcept {
            float a = Math::Dot(start - stroke.eye, stroke.forward);
            float b = Math::Dot(end - stroke.eye, stroke.forward);
            if (a < stroke.nearPlane && b < stroke.nearPlane)
                return true;
            if (a < stroke.nearPlane) {
                start = start + (end - start) * ((stroke.nearPlane - a) / (b - a));
                a = stroke.nearPlane;
            } else if (b < stroke.nearPlane) {
                end = end + (start - end) * ((stroke.nearPlane - b) / (a - b));
                b = stroke.nearPlane;
            }
            const auto normal = Math::Cross(end - start, stroke.perspective ? start - stroke.eye : stroke.forward);
            const auto screenNormal = normal - stroke.forward * Math::Dot(normal, stroke.forward);
            if (Math::Length(screenNormal) <= Math::DefaultEpsilon)
                return true;
            if (count + VerticesPerStroke > positions.size())
                return false;
            const auto offset = Math::Normalize(screenNormal) * stroke.halfWidth;
            const auto startOffset = offset * (stroke.perspective ? a : 1.0F);
            const auto endOffset = offset * (stroke.perspective ? b : 1.0F);
            const Math::Vec3 startMinimum = start - startOffset;
            const Math::Vec3 startMaximum = start + startOffset;
            const Math::Vec3 endMinimum = end - endOffset;
            const Math::Vec3 endMaximum = end + endOffset;
            positions[count++] = startMinimum;
            positions[count++] = endMinimum;
            positions[count++] = startMaximum;
            positions[count++] = startMaximum;
            positions[count++] = endMinimum;
            positions[count++] = endMaximum;
            return true;
        }
    }  // namespace

    /** @copydoc ViewportGridLineBatch::IsValid */
    bool ViewportGridLineBatch::IsValid() const noexcept {
        if (const std::size_t verticesPerPrimitive = topology == ViewportGridPrimitiveTopology::Lines ? 2 : 3;
            positions.size() % verticesPerPrimitive != 0 || !Math::IsFinite(color))
            return false;
        return std::ranges::all_of(positions, [](const Math::Vec3 position) {
            return Math::IsFinite(position);
        });
    }

    /** @copydoc ViewportGridGeometry::RegularLines */
    ViewportGridLineBatch ViewportGridGeometry::RegularLines() const noexcept {
        return {
            .positions = std::span<const Math::Vec3>{regularPositions.data(), regularVertexCount},
            .color = {RegularGridTone, RegularGridTone, RegularGridTone},
            .topology = ViewportGridPrimitiveTopology::Triangles,
        };
    }

    /** @copydoc ViewportGridGeometry::Axes */
    ViewportGridLineBatch ViewportGridGeometry::Axes() const noexcept {
        return {
            .positions = std::span<const Math::Vec3>{axisPositions.data(), axisVertexCount},
            .color = {AxisGridTone, AxisGridTone, AxisGridTone},
            .topology = ViewportGridPrimitiveTopology::Lines,
        };
    }

    /** @copydoc ViewportGridGeometry::IsValid */
    bool ViewportGridGeometry::IsValid() const noexcept {
        return regularVertexCount <= regularPositions.size() && axisVertexCount <= axisPositions.size() && std::isfinite(minorSpacing) &&
               minorSpacing > 0.0F && RegularLines().IsValid() && Axes().IsValid();
    }

    /** @copydoc BuildViewportGridGeometry */
    bool BuildViewportGridGeometry(const ViewportGridGeometryRequest &request, ViewportGridGeometry &output) noexcept {
        output = {};
        if (!request.camera.IsValid() || !std::isfinite(request.aspect) || request.aspect <= 0.0F ||
            !std::isfinite(request.viewportHeightPixels) || request.viewportHeightPixels <= 0.0F ||
            !std::isfinite(request.targetMinorSpacingPixels) || request.targetMinorSpacingPixels <= 0.0F ||
            !std::isfinite(request.targetLineWidthPixels) || request.targetLineWidthPixels <= 0.0F) {
            return false;
        }

        const float visibleHeight = request.camera.projection.kind == Render::RenderProjectionKind::Perspective
                                        ? 2.0F * Math::Length(request.camera.position - request.camera.target) *
                                              std::tan(request.camera.projection.verticalFovRadians * 0.5F)
                                        : request.camera.projection.orthographicHeight;
        if (!std::isfinite(visibleHeight) || visibleHeight <= Math::DefaultEpsilon)
            return false;

        const float farHalfHeight = request.camera.projection.kind == Render::RenderProjectionKind::Perspective
                                        ? request.camera.projection.farPlane * std::tan(request.camera.projection.verticalFovRadians * 0.5F)
                                        : request.camera.projection.orthographicHeight * 0.5F;
        const float farHalfWidth = farHalfHeight * request.aspect;
        const float coverageRadius = std::sqrt(request.camera.projection.farPlane * request.camera.projection.farPlane +
                                               farHalfWidth * farHalfWidth + farHalfHeight * farHalfHeight);
        if (!std::isfinite(coverageRadius))
            return false;
        output.minorSpacing = std::max(AdaptiveSpacing(visibleHeight, request.viewportHeightPixels, request.targetMinorSpacingPixels),
                                       RoundedSpacingAtLeast(coverageRadius / static_cast<float>(MaximumHalfLineCount)));
        const std::size_t halfLineCount =
            std::clamp(static_cast<std::size_t>(std::ceil(coverageRadius / output.minorSpacing)) + 1, std::size_t{2}, MaximumHalfLineCount);
        const float centerX = std::round(request.camera.position.x / output.minorSpacing) * output.minorSpacing;
        const float centerZ = std::round(request.camera.position.z / output.minorSpacing) * output.minorSpacing;
        const float halfExtent = static_cast<float>(halfLineCount) * output.minorSpacing;
        const float minimumX = centerX - halfExtent;
        const float maximumX = centerX + halfExtent;
        const float minimumZ = centerZ - halfExtent;
        const float maximumZ = centerZ + halfExtent;
        const auto &projection = request.camera.projection;
        const bool perspective = projection.kind == Render::RenderProjectionKind::Perspective;
        const float halfHeight = perspective ? std::tan(projection.verticalFovRadians * 0.5F) : projection.orthographicHeight * 0.5F;
        const GridStroke stroke{request.camera.position, Math::Normalize(request.camera.target - request.camera.position),
                                halfHeight * request.targetLineWidthPixels / request.viewportHeightPixels, projection.nearPlane,
                                perspective};
        // An edge-on plane projects to one line. Widening its overlapping strokes would obscure the horizon.
        if (std::abs(perspective ? stroke.eye.y : stroke.forward.y) <= Math::DefaultEpsilon)
            return output.IsValid();

        for (std::int64_t offset = -static_cast<std::int64_t>(halfLineCount); offset <= static_cast<std::int64_t>(halfLineCount);
             ++offset) {
            const float x = centerX + static_cast<float>(offset) * output.minorSpacing;
            const float z = centerZ + static_cast<float>(offset) * output.minorSpacing;

            const bool isAxisX = IsAxisCoordinate(x, output.minorSpacing);
            if (const bool appendedX =
                    isAxisX ? AppendLine(output.axisPositions, output.axisVertexCount, {x, 0.0F, minimumZ}, {x, 0.0F, maximumZ})
                            : AppendStroke(output.regularPositions, output.regularVertexCount, {x, 0.0F, minimumZ}, {x, 0.0F, maximumZ},
                                           stroke);
                !appendedX) {
                return false;
            }

            const bool isAxisZ = IsAxisCoordinate(z, output.minorSpacing);
            if (const bool appendedZ =
                    isAxisZ ? AppendLine(output.axisPositions, output.axisVertexCount, {minimumX, 0.0F, z}, {maximumX, 0.0F, z})
                            : AppendStroke(output.regularPositions, output.regularVertexCount, {minimumX, 0.0F, z}, {maximumX, 0.0F, z},
                                           stroke);
                !appendedZ) {
                return false;
            }
        }
        return output.IsValid();
    }

}  // namespace Horo::Editor
