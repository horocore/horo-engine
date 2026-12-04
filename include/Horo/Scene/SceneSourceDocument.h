#pragma once

/** @file SceneSourceDocument.h @brief Detached authored scene data and decoder provenance. */

#include "Horo/Scene/SceneSourceModel.h"

#include <vector>

namespace Horo::SceneSource {
    /** @brief Detached authored values; contains no editor session, mutation authority or runtime world. */
    struct SceneSourceDocument final {
        std::vector<SceneObjectSnapshot> objects;
        std::vector<ScenePrefabInstance> prefabInstances;
        /** @brief Transient sorted unique owners with component keys unhandled by this exact decoder.
         * This evidence is not persisted or emitted by EncodeSceneSource. Reference editors must not treat successful
         * legacy decoding as complete typed coverage when this list is nonempty. Raw source remains authoritative.
         */
        std::vector<SceneObjectId> unsupportedComponentOwners;
        std::vector<SceneChildReference> childScenes{}; /**< Typed source references, present only in admitted child-aware schema. */
    };
}  // namespace Horo::SceneSource
