#include "Horo/Scene/ScenePrefabProjectionModel.h"

#include <algorithm>

namespace Horo::SceneSource {
    /** @copydoc ScenePrefabProjection::HasBrokenInstances */
    bool ScenePrefabProjection::HasBrokenInstances() const noexcept {
        return std::ranges::any_of(instances, &ScenePrefabInstanceProjection::IsBroken);
    }
}  // namespace Horo::SceneSource
