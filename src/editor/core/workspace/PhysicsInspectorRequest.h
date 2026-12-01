#pragma once

/** @file PhysicsInspectorRequest.h @brief Detached Physics and collider gestures for the workspace host. */
#include "Horo/Editor/PhysicsInspectorTypes.h"
#include "Horo/Editor/SceneTransactionContext.h"

#include <cstdint>
#include <vector>

namespace Horo::Editor {
    /** @brief One detached Physics gesture, fenced to the exact projected owner state. */
    struct PhysicsInspectorRequest final {
        SceneTransactionContext context;
        std::uint64_t selectionRevision{};
        PhysicsInspectorValues values;
    };

    /** @brief Detached collider gesture tied to one exact document and collider-selection generation. */
    struct ColliderViewportRequest final {
        SceneTransactionContext context;
        std::uint64_t selectionRevision{};
        std::vector<ColliderEditTarget> selection;
        std::vector<ColliderTransformEdit> edits;
    };
}  // namespace Horo::Editor
