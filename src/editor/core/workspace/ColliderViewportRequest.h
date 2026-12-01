#pragma once

/** @file ColliderViewportRequest.h @brief Detached collider selection and transform gestures for the workspace host. */

#include "Horo/Editor/ColliderEditTypes.h"
#include "Horo/Editor/SceneTransactionContext.h"

#include <cstdint>
#include <vector>

namespace Horo::Editor {
    /** @brief Detached collider gesture tied to one exact document and collider-selection generation. */
    struct ColliderViewportRequest final {
        SceneTransactionContext context;
        std::uint64_t selectionRevision{};
        std::vector<ColliderEditTarget> selection;
        std::vector<ColliderTransformEdit> edits;
    };
}  // namespace Horo::Editor
