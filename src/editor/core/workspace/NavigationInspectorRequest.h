#pragma once

/** @file NavigationInspectorRequest.h @brief Detached navigation inspector request and publication fences. */

#include "Horo/Editor/NavigationDefinitionSnapshot.h"
#include "Horo/Editor/NavigationInspectorEdit.h"
#include "Horo/Editor/SceneTransactionContext.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyTarget.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Horo::Editor {
    struct PrefabHierarchyProjection;

    /** @brief Detached complete navigation gesture; host proves exact owner, descriptors, sources and selection before publication. */
    struct NavigationInspectorRequest final {
        SceneTransactionContext context;
        std::uint64_t selectionRevision{};
        std::vector<SceneSource::SceneObjectId> objects;
        std::optional<PrefabHierarchyTarget> prefab;
        std::shared_ptr<const PrefabHierarchyProjection> publication;
        std::vector<NavigationDefinitionSnapshot> definitions;
        std::vector<NavigationInspectorEdit> edits;
    };
}  // namespace Horo::Editor
