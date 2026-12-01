#pragma once

/** @file WorkspaceDocumentTab.h @brief Detached identity and dirty state for a persistent workspace tab. */

#include "Horo/Editor/EditorSurfaceIdentity.h"

namespace Horo::Editor {
    /** @brief Workspace-owned projection of one persistent document tab. */
    struct WorkspaceDocumentTab final {
        DocumentIdentity identity;
        bool dirty{false}; /**< True when the owning document has unsaved authored state. */
    };
}  // namespace Horo::Editor
