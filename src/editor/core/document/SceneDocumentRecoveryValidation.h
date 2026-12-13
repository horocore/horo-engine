#pragma once

/** @file SceneDocumentRecoveryValidation.h @brief Shared document admission for detached recovery snapshots. */
#include "editor/core/document/SceneDocument.h"

namespace Horo::Editor::SceneDocumentDetail {
    /** @brief Checks whether the captured scene can be opened without copying or replacing its contents.
     * @param snapshot Immutable recovery candidate.
     * @return The same validation result as loading the candidate into a new document.
     */
    [[nodiscard]] Result<void> ValidateRecoverySnapshot(const SceneDocumentSnapshot &snapshot);
}  // namespace Horo::Editor::SceneDocumentDetail
