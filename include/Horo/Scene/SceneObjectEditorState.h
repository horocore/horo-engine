#pragma once

/** @file SceneObjectEditorState.h
 * @brief Persisted visibility and lock values for an authored Scene object.
 */

namespace Horo::SceneSource {
    /** @brief Persisted editor-only visibility and interaction state for one authored object. */
    struct SceneObjectEditorState {
        bool visible{true}; /**< Local editor viewport visibility; runtime activation is unaffected. */
        bool locked{false}; /**< Local editor mutation lock; selection remains available for unlocking. */

        [[nodiscard]] constexpr bool operator==(const SceneObjectEditorState &) const noexcept = default;
    };
}  // namespace Horo::SceneSource
