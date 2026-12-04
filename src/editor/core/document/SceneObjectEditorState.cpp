#include "SceneObjectEditorState.h"

#include "Horo/Scene/SceneSourceModel.h"

#include <algorithm>
#include <cstddef>

namespace Horo::Editor {
    /** @copydoc ResolveSceneObjectEditorState */
    std::optional<ResolvedSceneObjectEditorState> ResolveSceneObjectEditorState(
        const std::span<const SceneSource::SceneObjectSnapshot> objects, const SceneSource::SceneObjectId object) noexcept {
        const auto local = std::ranges::find(objects, object, &SceneSource::SceneObjectSnapshot::id);
        if (local == objects.end())
            return std::nullopt;

        ResolvedSceneObjectEditorState resolved{.local = local->editorState,
                                                .effectivelyVisible = local->editorState.visible,
                                                .effectivelyLocked = local->editorState.locked};
        std::optional<SceneSource::SceneObjectId> parent = local->parent;
        std::size_t remainingDepth = objects.size();
        while (parent.has_value()) {
            if (remainingDepth-- == 0)
                return std::nullopt;
            const auto ancestor = std::ranges::find(objects, *parent, &SceneSource::SceneObjectSnapshot::id);
            if (ancestor == objects.end())
                return std::nullopt;
            if (!ancestor->editorState.visible) {
                resolved.effectivelyVisible = false;
                resolved.hiddenByParent = true;
            }
            if (ancestor->editorState.locked) {
                resolved.effectivelyLocked = true;
                resolved.lockedByParent = true;
            }
            parent = ancestor->parent;
        }
        return resolved;
    }
}  // namespace Horo::Editor
