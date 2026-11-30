#pragma once

/** @file AssetViewportPlacement.h @brief Placement and preview of dropped assets in a viewport snapshot. */

#include "Horo/Foundation/Result.h"
#include "Horo/Runtime/Scene/PrimitiveMesh.h"
#include "editor/renderer/EditorViewportScene.h"

#include <cstdint>
#include <vector>

namespace Horo::Runtime {
    class RuntimeSceneDefinition;
}

namespace Horo::Editor {
    struct EditorAssetMeshView;
    struct EditorViewportSceneSnapshot;

    struct AssetViewportPlacementRequest {
        const EditorViewportSceneSnapshot &scene;
        float normalizedX{};
        float normalizedY{};
        float aspect{1.0F};
        Math::ClipDepthRange depthRange{Math::ClipDepthRange::NegativeOneToOne};
        Math::Aabb localBounds{{-0.5F, -0.5F, -0.5F}, {0.5F, 0.5F, 0.5F}};
        bool snapToGrid{};
        float gridStep{1.0F};
        float fallbackDistance{5.0F};
    };

    enum class AssetViewportPlacementKind : std::uint8_t {
        Surface,
        GroundPlane,
        CameraFront,
    };

    struct AssetViewportPlacement {
        Math::Vec3 worldPosition{};
        AssetViewportPlacementKind kind{AssetViewportPlacementKind::CameraFront};
    };

    /** @brief Resolves surface, XZ work-plane, and camera-front placement without mutating scene state. */
    [[nodiscard]] Result<AssetViewportPlacement> ResolveAssetViewportPlacement(const AssetViewportPlacementRequest &request);

    /** @brief Replaces the transient, non-pickable asset placement preview in one viewport snapshot. */
    [[nodiscard]] Result<void> ApplyAssetViewportPlacementPreview(EditorViewportSceneSnapshot &scene, const EditorAssetMeshView &mesh,
                                                                  const AssetViewportPlacement &placement);

    /** @brief Detached ordinary-path prefab geometry; leases own every borrowed preview resource. */
    struct PrefabDropGeometry final {
        std::vector<Runtime::PrimitiveMeshLease> leases;
        std::vector<EditorViewportInstance> instances;
        Math::Aabb bounds{{-0.5F, -0.5F, -0.5F}, {0.5F, 0.5F, 0.5F}};
    };

    /** @brief Extracts prefab geometry without activation or document mutation.
     * @param definition Canonical detached Scene conversion with identity placement. @param meshes Bounded owner cache.
     * @return Complete geometry with exact composed bounds, or typed failure; non-renderable prefabs use the unit placement marker.
     */
    [[nodiscard]] Result<PrefabDropGeometry> PreparePrefabDropGeometry(const Runtime::RuntimeSceneDefinition &definition,
                                                                       Runtime::PrimitiveMeshCache &meshes);

    /** @brief Appends non-pickable prefab ghosts through the same placement transform used by the final command.
     * @param scene Owner snapshot. @param geometry Complete pinned geometry. @param placement World-space placement.
     * @return Success or invalid geometry failure. This never activates a RuntimeScene.
     */
    [[nodiscard]] Result<void> ApplyPrefabDropPreview(EditorViewportSceneSnapshot &scene, const PrefabDropGeometry &geometry,
                                                      const Math::Transform &placement);

    /** @brief Removes the transient asset placement preview and its orphaned resource view. */
    [[nodiscard]] bool ClearAssetViewportPlacementPreview(EditorViewportSceneSnapshot &scene) noexcept;
}  // namespace Horo::Editor
