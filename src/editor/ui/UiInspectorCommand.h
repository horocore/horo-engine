#pragma once

/** @file UiInspectorCommand.h
 * @brief Applies a detached Inspector presentation edit at the workspace ownership boundary.
 */

#include "Horo/Foundation/Result.h"

#include <cstdint>

namespace Horo::Editor {
    class UiCanvasDocument;
    struct UiCanvasSetPresentation;
    struct UiInspectorContext;
    struct UiInspectorResourceSnapshot;

    /** @brief Checks current selection and exact publication fences before canonical command execution.
     * @param owner Current document owner.
     * @param expected View-captured fences.
     * @param selectionRevision Current host selection revision.
     * @param command Prepared canonical presentation edit.
     * @param resources Current pinned host capability; required when changing resource references or their selected visual state.
     * @return Canonical execution outcome; stale, closed or mismatched selection publishes nothing.
     */
    [[nodiscard]] Result<void> ExecuteUiInspectorPresentation(UiCanvasDocument &owner, const UiInspectorContext &expected,
                                                              std::uint64_t selectionRevision, const UiCanvasSetPresentation &command,
                                                              const UiInspectorResourceSnapshot *resources = nullptr);
}  // namespace Horo::Editor
