#pragma once

/** @file ColliderPresentation.h @brief Detached collider values, analytic guides, picking and transform previews. */

#include "Horo/Editor/ColliderEditTypes.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Runtime/Scene/PhysicsSceneComponents.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Horo::Editor {
    /** @brief Detached authored child projected in its explicit body's space, with no runtime handles. */
    struct ColliderPresentation final {
        ColliderEditTarget target;
        Runtime::PhysicsBodyReference body;
        std::uint64_t generation{};
        Runtime::PhysicsAnalyticCollider shape;
        Math::Transform localTransform;
        Math::Mat4 bodyToWorld{Math::Mat4::Identity()};
        bool editable{};
        bool visible{};
        std::optional<Error> diagnostic; /**< Unsupported asset sources and invalid body transforms remain explicit. */
    };

    /** @brief Fixed-storage world-space wireframe segment. */
    struct ColliderWireSegment final {
        Math::Vec3 first;
        Math::Vec3 second;
    };

    /** @brief Bounded overlay geometry; no per-frame allocation or native renderer dependency. */
    struct ColliderWireframe final {
        std::array<ColliderWireSegment, 160> segments{};
        std::size_t count{};
    };

    /** @brief Generate finite box/sphere/capsule/plane guides from the same geometry used by picking.
     * @param collider Current detached projection or transient preview. @return Fixed world segments or its diagnostic.
     */
    [[nodiscard]] Result<ColliderWireframe> BuildColliderWireframe(const ColliderPresentation &collider);
    /** @brief Pick exact analytic surfaces, preserving world ray distance under local affine inversion.
     * @param colliders Current committed/preview projections. @param ray Normalized finite world ray segment.
     * @return Nearest visible supported child identity, stable on ties, or invalid-ray failure.
     */
    [[nodiscard]] Result<std::optional<ColliderEditTarget>> PickPhysicsCollider(std::span<const ColliderPresentation> colliders,
                                                                                const Math::Ray &ray);
    /** @brief Evaluate a shared world-space group delta around the primary child's pivot.
     * @param selection Primary-first committed child projections retained for the gesture.
     * @param primaryDraft New primary body-local pose/scale. @param snap Enable 0.1 m, 15 degree and 10 percent increments.
     * @param snapAxesWorld World orientation of the active snapping axes; identity selects the world grid.
     * @return Absolute generation-fenced edits, or unsupported shear/nonuniform sphere/capsule and invalid input errors.
     * @details Snap is relative to the captured primary. No owner, history or source is mutated.
     */
    [[nodiscard]] Result<std::vector<ColliderTransformEdit>> EvaluateColliderGroupTransform(std::span<const ColliderPresentation> selection,
                                                                                            Math::Transform primaryDraft, bool snap,
                                                                                            Math::Quaternion snapAxesWorld = {});
}  // namespace Horo::Editor
