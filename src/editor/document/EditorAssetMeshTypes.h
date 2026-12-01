#pragma once

/** @file EditorAssetMeshTypes.h @brief Imported mesh views and leases independent of their cache. */

#include "Horo/Runtime/Render/RenderScene.h"

#include <memory>

namespace Horo::Editor {
    /** @brief Synchronous immutable borrow from an imported mesh owner. */
    struct EditorAssetMeshView {
        Render::RenderMeshSourceHandle handle;
        const Render::MeshData *mesh{};
    };

    /** @brief Immutable ownership pin for an existing canonical imported mesh generation. */
    struct EditorAssetMeshLease {
        Render::RenderMeshSourceHandle handle;
        std::shared_ptr<const Render::MeshData> mesh;
    };
}  // namespace Horo::Editor
