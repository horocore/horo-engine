#include "EditorViewportSceneSnapshot.h"

#include <algorithm>
#include <utility>

namespace Horo::Editor {
    /** @copydoc EditorViewportSceneSnapshot::View */
    EditorViewportSceneView EditorViewportSceneSnapshot::View() const noexcept {
        return EditorViewportSceneView{camera,
                                       meshResources,
                                       instances,
                                       lights,
                                       runtimeSceneId.value,
                                       ComputeEditorViewportLightRevision(lights),
                                       cameraCrossFade,
                                       {runtimeSceneId.value, instanceMotionObjects}};
    }

    /** @copydoc EditorViewportSceneSnapshot::PickingView */
    EditorViewportPickingView EditorViewportSceneSnapshot::PickingView() const & noexcept {
        return {View(), runtimeSceneId, instanceObjects, instancePickable};
    }

    /** @copydoc EditorViewportSceneState::Replace */
    void EditorViewportSceneState::Replace(EditorViewportSceneSnapshot snapshot) {
        const bool meshResourcesChanged =
            !std::ranges::equal(m_snapshot.meshResources, snapshot.meshResources, std::ranges::equal_to{},
                                &EditorViewportMeshResourceView::handle, &EditorViewportMeshResourceView::handle);
        m_snapshot = std::move(snapshot);
        if (meshResourcesChanged)
            ++m_meshResourceGeneration;
    }

    /** @copydoc EditorViewportSceneState::Clear */
    void EditorViewportSceneState::Clear() noexcept {
        const bool hadMeshResources = !m_snapshot.meshResources.empty();
        m_snapshot = {};
        m_cameraPreviewError.reset();
        if (hadMeshResources)
            ++m_meshResourceGeneration;
    }

    /** @copydoc EditorViewportSceneState::View */
    EditorViewportSceneView EditorViewportSceneState::View() const noexcept {
        return m_snapshot.View();
    }
}  // namespace Horo::Editor
