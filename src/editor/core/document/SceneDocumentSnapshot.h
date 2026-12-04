#pragma once

/** @file SceneDocumentSnapshot.h @brief Owning authored Scene values with their committed revision and state. */

#include "Horo/Scene/SceneSourceModel.h"
#include "editor/core/document/EditorDocumentRevision.h"

#include <vector>

namespace Horo::Editor {
    using SceneObjectComponentSet = SceneSource::SceneObjectComponentSet;
    using SceneObjectSnapshot = SceneSource::SceneObjectSnapshot;
    using ScenePrefabInstance = SceneSource::ScenePrefabInstance;
    using SceneChildReference = SceneSource::SceneChildReference;

    /** @brief Detached value snapshot of an entire committed scene document. */
    struct SceneDocumentSnapshot {
        DocumentRevision revision;
        DocumentStateId state;
        std::vector<SceneObjectSnapshot> objects;
        std::vector<ScenePrefabInstance> prefabInstances;
        std::vector<SceneChildReference> childScenes{};
    };
}  // namespace Horo::Editor
