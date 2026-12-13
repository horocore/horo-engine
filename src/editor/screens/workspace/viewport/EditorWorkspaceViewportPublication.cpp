#include "EditorWorkspaceViewportPublication.h"

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceViewportPublication::XrReviewGhosts::XrReviewGhosts */
    EditorWorkspaceViewportPublication::XrReviewGhosts::XrReviewGhosts(const Runtime::SceneRuntimeId scene,
                                                                       const Runtime::SceneDefinitionRevision definitionRevision,
                                                                       const std::uint64_t review, const CancellationToken &parent,
                                                                       const std::span<const EditorViewportInstance> draws)
        : scene(scene), definitionRevision(definitionRevision), review(review), lifetime(parent), draws(draws.begin(), draws.end()) {}

    /** @copydoc EditorWorkspaceViewportPublication::XrReviewGhosts::~XrReviewGhosts */
    EditorWorkspaceViewportPublication::XrReviewGhosts::~XrReviewGhosts() {
        lifetime.RequestCancellation();
    }

    /** @copydoc EditorWorkspaceViewportPublication::EditorWorkspaceViewportPublication */
    EditorWorkspaceViewportPublication::EditorWorkspaceViewportPublication(const SceneDocument &document, EditorDataBus &events)
        : model(events), xrSource(document, primitiveMeshes, assetMeshes) {}
}  // namespace Horo::Editor
