#pragma once

/**
 * @file AssetSceneDrop.h
 * @brief Content Browser payloads and asset drop policy.
 */

#include "Horo/Assets/AssetId.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/core/document/EditorDocumentRevision.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Horo::Editor {
    inline constexpr char AssetSceneDragPayloadType[] = "HORO_ASSET_REFERENCE";

    /** @brief Exact workspace opening and scene state at drag start; never reconstructed from the drop target. */
    struct AssetSceneDropFence final {
        Assets::AssetId session;
        DocumentRevision revision;
        std::uint64_t replacementEpoch{};
        [[nodiscard]] bool operator==(const AssetSceneDropFence &) const noexcept = default;
    };

    /** @brief Bounded stable reference copied into the process-local ImGui drag payload. */
    struct AssetSceneDragPayload {
        std::array<char, 37> assetId{};
        std::array<char, 64> assetType{};
        std::array<char, 1024> absolutePath{};
        bool registered{};
        AssetSceneDropFence fence;
    };

    /** @brief Destination semantics shared by viewport and hierarchy adapters. */
    enum class AssetSceneDropTarget : std::uint8_t {
        Viewport,
        HierarchyRoot,
        HierarchyChild,
        HierarchySibling,
    };

    /** @brief Visual row zone selected while an asset is dragged over one hierarchy object. */
    enum class HierarchyAssetDropZone : std::uint8_t {
        BeforeSibling,
        Child,
        AfterSibling,
    };

    /** @brief Parent and semantic target resolved from one hierarchy-row hover position. */
    struct HierarchyAssetDropPlacement {
        std::optional<SceneSource::SceneObjectId> parent;
        AssetSceneDropTarget target{AssetSceneDropTarget::HierarchyChild};
        HierarchyAssetDropZone zone{HierarchyAssetDropZone::Child};
    };

    /** @brief Controller command payload produced by one accepted asset drop. */
    struct AssetSceneDropRequest {
        std::string assetId;
        std::string assetType;
        std::string absoluteAssetPath; /**< Canonical source path copied from the drag payload. */
        std::optional<SceneSource::SceneObjectId> parent;
        AssetSceneDropTarget target{AssetSceneDropTarget::HierarchyRoot};
        float normalizedX{0.5F};
        float normalizedY{0.5F};
        float aspect{1.0F};
        Math::ClipDepthRange depthRange{Math::ClipDepthRange::NegativeOneToOne};
        DocumentRevision documentRevision{};
        AssetSceneDropFence fence;
    };

    enum class AssetSceneDropRejection : std::uint8_t {
        None,
        InvalidPayload,
        Unregistered,
        UnsupportedType,
    };

    struct AssetSceneDropPolicyResult {
        bool canInstantiate{};
        AssetSceneDropRejection rejection{AssetSceneDropRejection::InvalidPayload};
    };

    /** @brief Creates a bounded payload from one Content Browser entry. */
    [[nodiscard]] AssetSceneDragPayload MakeAssetSceneDragPayload(std::string_view assetId, std::string_view assetType,
                                                                  std::string_view absolutePath, bool registered) noexcept;

    /** @brief Validates bounded payload termination, version, identity, and supported type. */
    [[nodiscard]] AssetSceneDropPolicyResult EvaluateAssetSceneDrop(const AssetSceneDragPayload &payload) noexcept;

    /** @brief Returns true for asset types that the current authored scene model can instantiate directly. */
    [[nodiscard]] bool CanInstantiateAssetType(std::string_view assetType) noexcept;

    /** @brief Resolves row-edge sibling placement and row-center child placement. */
    [[nodiscard]] HierarchyAssetDropPlacement ResolveHierarchyAssetDropPlacement(float normalizedRowY, SceneSource::SceneObjectId hoveredObject,
                                                                                 std::optional<SceneSource::SceneObjectId> hoveredParent) noexcept;
}  // namespace Horo::Editor
