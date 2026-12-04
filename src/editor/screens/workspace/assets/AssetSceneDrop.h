#pragma once

/**
 * @file AssetSceneDrop.h
 * @brief Content Browser payloads and asset drop policy.
 */

#include "Horo/Scene/SceneObjectId.h"
#include "editor/screens/workspace/assets/AssetSceneDropRequest.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace Horo::Editor {
    inline constexpr char AssetSceneDragPayloadType[] = "HORO_ASSET_REFERENCE";

    /** @brief Bounded stable reference copied into the process-local ImGui drag payload. */
    struct AssetSceneDragPayload {
        std::array<char, 37> assetId{};
        std::array<char, 64> assetType{};
        std::array<char, 1024> absolutePath{};
        bool registered{};
        AssetSceneDropFence fence;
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

    /**
     * @brief Copies a process-local Asset drag payload after the adapter matches its type.
     * @param data Borrowed payload bytes readable for the supplied size, or null.
     * @param size Number of bytes reported by the drag adapter.
     * @return An owned payload with terminated identity and type fields, or empty for a malformed payload.
     */
    [[nodiscard]] std::optional<AssetSceneDragPayload> DecodeAssetSceneDragPayload(const void *data, std::size_t size) noexcept;

    /** @brief Validates bounded payload termination, registration, identity, and supported type. */
    [[nodiscard]] AssetSceneDropPolicyResult EvaluateAssetSceneDrop(const AssetSceneDragPayload &payload) noexcept;

    /** @brief Returns true for asset types that the current authored scene model can instantiate directly. */
    [[nodiscard]] bool CanInstantiateAssetType(std::string_view assetType) noexcept;

    /** @brief Resolves row-edge sibling placement and row-center child placement. */
    [[nodiscard]] HierarchyAssetDropPlacement ResolveHierarchyAssetDropPlacement(float normalizedRowY, SceneSource::SceneObjectId hoveredObject,
                                                                                 std::optional<SceneSource::SceneObjectId> hoveredParent) noexcept;
}  // namespace Horo::Editor
