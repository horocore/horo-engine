#pragma once

/** @file PrefabDropGeometry.h @brief Cold preparation of placement geometry from a detached prefab definition. */

#include "AssetViewportPlacement.h"

namespace Horo::Runtime {
    class RuntimeSceneDefinition;
}

namespace Horo::Editor {
    /** @brief Extracts prefab geometry without activation or document mutation.
     * @param definition Canonical detached Scene conversion with identity placement. @param meshes Bounded owner cache.
     * @return Complete geometry with exact composed bounds, or typed failure; non-renderable prefabs use the unit placement marker.
     */
    [[nodiscard]] Result<PrefabDropGeometry> PreparePrefabDropGeometry(const Runtime::RuntimeSceneDefinition &definition,
                                                                       Runtime::PrimitiveMeshCache &meshes);
}  // namespace Horo::Editor
