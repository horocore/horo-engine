#include "PrefabDropGeometry.h"

#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"

#include <algorithm>
#include <map>
#include <utility>

namespace Horo::Editor {
    /** @copydoc PreparePrefabDropGeometry */
    Result<PrefabDropGeometry> PreparePrefabDropGeometry(const Runtime::RuntimeSceneDefinition &definition,
                                                         Runtime::PrimitiveMeshCache &meshes) {
        PrefabDropGeometry result;
        std::map<Runtime::SceneObjectId, Math::Mat4> worlds;
        bool hasBounds = false;
        for (const auto &entity : definition.Entities()) {
            Math::Mat4 world = entity.localTransform.ToMatrix();
            if (entity.parent) {
                const auto parent = worlds.find(*entity.parent);
                if (parent == worlds.end())
                    return Result<PrefabDropGeometry>::Failure(Error{.message = "Prefab preview parent order is invalid."});
                world = Math::Multiply(parent->second, world);
            }
            worlds.try_emplace(entity.object, world);
            if (!entity.primitiveMesh)
                continue;
            auto acquired = meshes.Acquire(*entity.primitiveMesh);
            if (acquired.HasError())
                return Result<PrefabDropGeometry>::Failure(acquired.ErrorValue());
            auto lease = std::move(acquired).Value();
            auto bounds = Math::TransformAabb(lease.Data().localBounds, world);
            if (bounds.HasError())
                return Result<PrefabDropGeometry>::Failure(bounds.ErrorValue());
            if (!hasBounds) {
                result.bounds = bounds.Value();
                hasBounds = true;
            } else {
                const auto &other = bounds.Value();
                result.bounds.minimum = {std::min(result.bounds.minimum.x, other.minimum.x),
                                         std::min(result.bounds.minimum.y, other.minimum.y),
                                         std::min(result.bounds.minimum.z, other.minimum.z)};
                result.bounds.maximum = {std::max(result.bounds.maximum.x, other.maximum.x),
                                         std::max(result.bounds.maximum.y, other.maximum.y),
                                         std::max(result.bounds.maximum.z, other.maximum.z)};
            }
            result.instances.emplace_back(Render::RenderMeshSourceHandle{lease.Id(), 1}, world, lease.Data().localBounds,
                                          Render::CoreDefaultMaterial);
            result.leases.push_back(std::move(lease));
        }
        // Empty/light-only prefabs still expose a visible placement marker, never authored geometry.
        if (result.instances.empty()) {
            auto marker = meshes.Acquire(Runtime::PrimitiveMeshDescriptor{});
            if (marker.HasError())
                return Result<PrefabDropGeometry>::Failure(marker.ErrorValue());
            auto lease = std::move(marker).Value();
            result.instances.emplace_back(Render::RenderMeshSourceHandle{lease.Id(), 1}, Math::Mat4::Identity(), lease.Data().localBounds,
                                          Render::CoreDefaultMaterial);
            result.leases.push_back(std::move(lease));
        }
        return Result<PrefabDropGeometry>::Success(std::move(result));
    }
}  // namespace Horo::Editor
