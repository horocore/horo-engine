#pragma once

/** @file PhysicsDebugGeometry.h
 * @brief Allocation-free viewport markers for a completed Physics publication.
 */

#include "Horo/Physics/PhysicsDebugSnapshot.h"
#include "editor/renderer/grid/EditorViewportGridGeometry.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Horo::Editor {
    /** @brief Depth state required when submitting the returned triangle batch. */
    enum class PhysicsDebugDepth : std::uint8_t {
        SceneTested,
        AlwaysVisible
    };

    /** @brief One requested layer, optionally restricted to an exact body generation. */
    struct PhysicsDebugGeometryRequest {
        Physics::PhysicsWorldId world;
        Physics::PhysicsPublishedTick published;
        Physics::PhysicsDebugCategory category{Physics::PhysicsDebugCategory::Contact};
        std::optional<Physics::BodyHandle> selectedBody;
        PhysicsDebugDepth depth{PhysicsDebugDepth::SceneTested};
        float thicknessMeters{0.02F};    /**< World-space diameter at the observation point. */
        float normalLengthMeters{0.15F}; /**< Normal tip distance, greater than half the diameter. */
    };

    /** @brief Distinguishes empty observations from rejected requests and absent producers. */
    enum class PhysicsDebugGeometryStatus : std::uint8_t {
        Ready,
        InvalidRequest,
        StalePublication,
        UnsupportedCategory,
        Unavailable
    };

    /** @brief One octahedron per copied point, elongated along a supplied normal only. */
    inline constexpr std::size_t PhysicsDebugMarkerVertices = 24;

    /** @brief Borrowed triangles and separate source, malformed sample and output capacity evidence. */
    struct PhysicsDebugGeometry {
        PhysicsDebugGeometryStatus status{PhysicsDebugGeometryStatus::InvalidRequest};
        PhysicsDebugDepth depth{PhysicsDebugDepth::SceneTested};
        ViewportGridLineBatch batch;
        Physics::PhysicsDebugCategoryEvidence evidence;
        std::size_t requiredVertexCount{};
        std::size_t invalidSamples{};
        bool omittedContactPoints{};

        /** @brief Reports whether all requested evidence fit and was drawable.
         * @return True for an available empty category or a lossless build.
         */
        [[nodiscard]] bool Complete() const noexcept {
            return status == PhysicsDebugGeometryStatus::Ready && !evidence.truncated && !evidence.dropped && !omittedContactPoints &&
                   !invalidSamples && batch.positions.size() == requiredVertexCount;
        }
    };

    /** @brief Builds whole markers in snapshot order without accessing the live world.
     * @param snapshot Immutable observation borrowed only during this call.
     * @param request Current world publication, layer, body filter and display policy.
     * @param output Caller-owned storage, which must outlive use of the resulting batch.
     * @return A complete marker prefix and issue counts. Rejected requests expose no vertices.
     */
    [[nodiscard]] PhysicsDebugGeometry BuildPhysicsDebugGeometry(const Physics::PhysicsDebugSnapshot &snapshot,
                                                                 const PhysicsDebugGeometryRequest &request,
                                                                 std::span<Math::Vec3> output) noexcept;
}  // namespace Horo::Editor
