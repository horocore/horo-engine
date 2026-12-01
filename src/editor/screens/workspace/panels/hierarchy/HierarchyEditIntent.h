#pragma once

/** @file HierarchyEditIntent.h @brief Scene editing intents emitted by the Hierarchy session. */

#include "Horo/Runtime/Scene/PrimitiveCatalog.h"
#include "Horo/Scene/SceneObjectEditorState.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyCommand.h"

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Horo::Editor {
    /** @brief Complete ordinary scene selection used for selection and batch deletion. */
    struct HierarchySelectionIntent {
        enum class Action : std::uint8_t {
            Select,
            Delete
        };

        Action action{Action::Select};
        std::vector<SceneSource::SceneObjectId> objects;
        std::optional<SceneSource::SceneObjectId> primary;
    };

    /** @brief Creates a primitive under the chosen authored parent or at the scene root. */
    struct HierarchyPrimitiveIntent {
        Runtime::PrimitiveId primitive;
        std::optional<SceneSource::SceneObjectId> parent;
    };

    /** @brief Duplicates one ordinary authored object. */
    struct HierarchyDuplicateIntent {
        SceneSource::SceneObjectId object;
    };

    /** @brief Renames one ordinary authored object to a validated candidate name. */
    struct HierarchyRenameIntent {
        SceneSource::SceneObjectId object;
        std::string name;
    };

    /** @brief Replaces one ordinary authored object's local visibility and lock values. */
    struct HierarchyEditorStateIntent {
        SceneSource::SceneObjectId object;
        SceneSource::SceneObjectEditorState state;
    };

    /** @brief One Hierarchy gesture. An empty edit clears the current frame command. */
    using HierarchyEditIntent = std::variant<std::monostate, HierarchySelectionIntent, HierarchyPrimitiveIntent, HierarchyDuplicateIntent,
                                             HierarchyRenameIntent, HierarchyEditorStateIntent, PrefabHierarchyCommand>;
}  // namespace Horo::Editor
