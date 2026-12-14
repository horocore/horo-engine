#include "editor/screens/workspace/assets/AssetSceneDrop.h"

#include <algorithm>
#include <cstring>

namespace Horo::Editor {
    namespace {
        template <std::size_t Size> void CopyBounded(std::array<char, Size> &destination, const std::string_view source) noexcept {
            const std::size_t count = std::min(source.size(), Size - 1);
            if (count != 0)
                std::memcpy(destination.data(), source.data(), count);
            destination[count] = '\0';
        }

        template <std::size_t Size> [[nodiscard]] bool IsTerminated(const std::array<char, Size> &value) noexcept {
            return std::ranges::find(value, '\0') != value.end();
        }
    }  // namespace

    AssetSceneDragPayload MakeAssetSceneDragPayload(const std::string_view assetId, const std::string_view assetType,
                                                    const std::string_view absolutePath, const bool registered) noexcept {
        AssetSceneDragPayload payload;
        CopyBounded(payload.assetId, assetId);
        CopyBounded(payload.assetType, assetType);
        CopyBounded(payload.absolutePath, absolutePath);
        payload.registered = registered && assetId.size() < payload.assetId.size() && assetType.size() < payload.assetType.size() &&
                             absolutePath.size() < payload.absolutePath.size();
        return payload;
    }

    /** @copydoc DecodeAssetSceneDragPayload */
    std::optional<AssetSceneDragPayload> DecodeAssetSceneDragPayload(const void *data, const std::size_t size) noexcept {
        AssetSceneDragPayload result;
        if (data == nullptr || size != sizeof(result))
            return std::nullopt;
        std::memcpy(&result, data, sizeof(result));
        if (result.assetId.back() != '\0' || result.assetType.back() != '\0')
            return std::nullopt;
        return result;
    }

    bool CanInstantiateAssetType(const std::string_view assetType) noexcept {
        return assetType == "core.mesh" || assetType == "core.prefab";
    }

    AssetSceneDropPolicyResult EvaluateAssetSceneDrop(const AssetSceneDragPayload &payload) noexcept {
        using enum AssetSceneDropRejection;
        if (!IsTerminated(payload.assetId) || !IsTerminated(payload.assetType) || !IsTerminated(payload.absolutePath)) {
            return {false, InvalidPayload};
        }
        if (!payload.registered || payload.assetId.front() == '\0')
            return {false, Unregistered};
        if (const auto parsed = Assets::AssetId::Parse(payload.assetId.data()); parsed.HasError())
            return {false, InvalidPayload};
        if (!CanInstantiateAssetType(payload.assetType.data()))
            return {false, UnsupportedType};
        return {true, None};
    }

    HierarchyAssetDropPlacement ResolveHierarchyAssetDropPlacement(const float normalizedRowY,
                                                                   const SceneSource::SceneObjectId hoveredObject,
                                                                   const std::optional<SceneSource::SceneObjectId> hoveredParent) noexcept {
        constexpr float siblingEdgeRatio = 0.25F;
        using enum AssetSceneDropTarget;
        using enum HierarchyAssetDropZone;
        if (normalizedRowY <= siblingEdgeRatio)
            return {hoveredParent, HierarchySibling, BeforeSibling};
        if (normalizedRowY >= 1.0F - siblingEdgeRatio)
            return {hoveredParent, HierarchySibling, AfterSibling};
        return {hoveredObject, HierarchyChild, Child};
    }
}  // namespace Horo::Editor
