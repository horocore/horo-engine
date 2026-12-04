#include "EditorWorkspaceViewportPublication.h"

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceViewportPublication::EditorWorkspaceViewportPublication */
    EditorWorkspaceViewportPublication::EditorWorkspaceViewportPublication(const SceneDocument &document, EditorDataBus &events)
        : model(events), xrSource(document, primitiveMeshes, assetMeshes) {}
}  // namespace Horo::Editor
