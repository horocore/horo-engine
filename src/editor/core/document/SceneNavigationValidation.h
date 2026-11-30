#pragma once

/** @file SceneNavigationValidation.h @brief Validation of authored navigation graphs. */

#include "Horo/Foundation/Result.h"
#include "Horo/Scene/SceneSourceModel.h"

#include <optional>
#include <span>
#include <utility>

namespace Horo::Editor::SceneDocumentDetail {
    /**
     * @brief Validates cross-object navigation references in the proposed scene.
     * @param objects Authored scene objects.
     * @param replacement Optional component override for an existing object.
     * @param appended Optional components of a new object.
     * @return The navigation graph validation result.
     */
    [[nodiscard]] Result<void> ValidateSceneNavigationComponents(
        std::span<const SceneSource::SceneObjectSnapshot> objects,
        std::optional<std::pair<SceneSource::SceneObjectId, const SceneSource::SceneObjectComponentSet *>> replacement = std::nullopt,
        const SceneSource::SceneObjectComponentSet *appended = nullptr);
}  // namespace Horo::Editor::SceneDocumentDetail
