#pragma once

/** @file PhysicsInspectorRequest.h @brief Detached Physics Inspector Apply request. */

#include "Horo/Editor/PhysicsInspectorTypes.h"
#include "Horo/Editor/SceneTransactionContext.h"

#include <cstdint>

namespace Horo::Editor {
    /** @brief One detached Physics gesture, fenced to the exact projected owner state. */
    struct PhysicsInspectorRequest final {
        SceneTransactionContext context;
        std::uint64_t selectionRevision{};
        PhysicsInspectorValues values;
    };
}  // namespace Horo::Editor
