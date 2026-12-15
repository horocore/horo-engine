#pragma once

/** @file SceneObjectEditorState.h @brief Visibility and lock resolution over detached authored objects. */

#include "Horo/Scene/SceneObjectEditorState.h"
#include "Horo/Scene/SceneObjectId.h"

#include <optional>
#include <span>

namespace Horo::SceneSource {
    struct SceneObjectSnapshot;
}

namespace Horo::Editor {
    using SceneObjectEditorState = SceneSource::SceneObjectEditorState;

    /** @brief Local and ancestor-resolved editor state for one object. */
    struct ResolvedSceneObjectEditorState {
        SceneSource::SceneObjectEditorState local; /**< Authored local value retained independently of ancestors. */
        bool effectivelyVisible{true};             /**< True only when the object and every ancestor are visible. */
        bool effectivelyLocked{false};             /**< True when the object or at least one ancestor is locked. */
        bool hiddenByParent{false};                /**< Whether an ancestor contributes effective invisibility. */
        bool lockedByParent{false};                /**< Whether an ancestor contributes the effective lock. */
    };

    /**
     * @brief Resolves local and inherited editor visibility/lock state.
     * @param objects Immutable objects from one coherent scene snapshot.
     * @param object Stable object identity to resolve.
     * @return Resolved state, or empty when the object or an ancestor chain is invalid.
     */
    [[nodiscard]] std::optional<ResolvedSceneObjectEditorState> ResolveSceneObjectEditorState(
        std::span<const SceneSource::SceneObjectSnapshot> objects, SceneSource::SceneObjectId object) noexcept;
}  // namespace Horo::Editor

namespace Horo::Editor::SceneDocumentDetail {
    /** @brief Reports an authored or inherited lock for a resolvable object. */
    [[nodiscard]] inline bool IsEffectivelyLocked(std::span<const SceneSource::SceneObjectSnapshot> objects,
                                                  SceneSource::SceneObjectId object) noexcept {
        const auto state = ResolveSceneObjectEditorState(objects, object);
        return state.has_value() && state->effectivelyLocked;
    }
}  // namespace Horo::Editor::SceneDocumentDetail
