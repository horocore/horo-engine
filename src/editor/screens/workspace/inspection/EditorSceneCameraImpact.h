#pragma once

/** @file EditorSceneCameraImpact.h @brief Camera effects of authored Scene review changes. */

#include "Horo/Foundation/Result.h"

#include <cstdint>
#include <span>

namespace Horo::Runtime {
    class RuntimeSceneView;
}

namespace Horo::Editor {
    /** @brief Checks whether the reviewed changes affect a committed Scene camera.
     * @param scene The current authored Scene view for the reviewed revision.
     * @param transforms Bounded authored IDs whose transforms change.
     * @param removals Bounded authored IDs proposed for removal.
     * @return Whether a camera is removed or inherits a changed transform, or an error if its ancestry cannot be read.
     */
    [[nodiscard]] Result<bool> ReadAgentSceneCameraImpact(const Runtime::RuntimeSceneView &scene, std::span<const std::uint64_t> transforms,
                                                          std::span<const std::uint64_t> removals);
}  // namespace Horo::Editor
