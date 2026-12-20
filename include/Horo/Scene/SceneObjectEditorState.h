#pragma once

/** @file SceneObjectEditorState.h
 * @brief Persisted visibility and lock values for an authored Scene object.
 */

#include <array>
#include <cstdint>
#include <optional>

namespace Horo::SceneSource {
    /** @brief Normalized RGB bytes used for editor previews only. */
    using ScenePreviewColor = std::array<std::uint8_t, 3>;

    /** @brief Persisted editor-only visibility and interaction state for one authored object. */
    struct SceneObjectEditorState {
        bool visible{true}; /**< Local editor viewport visibility; runtime activation is unaffected. */
        bool locked{false}; /**< Local editor mutation lock; selection remains available for unlocking. */

        std::optional<ScenePreviewColor> tint;       /**< Mesh preview tint before selection highlighting. */
        std::optional<ScenePreviewColor> background; /**< Viewport clear color and initial framing from a root camera. */
        bool tiledFloor{false};                      /**< Preview a five-by-five subdivided grid on local box faces. */

        [[nodiscard]] constexpr bool operator==(const SceneObjectEditorState &) const noexcept = default;
    };
}  // namespace Horo::SceneSource
