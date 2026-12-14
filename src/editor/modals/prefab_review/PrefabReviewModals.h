#pragma once

/** @file PrefabReviewModals.h @brief Factories for workspace-owned Prefab review flows. */
#include "editor/screens/workspace/prefab/PrefabReviewState.h"

#include <array>
#include <functional>
#include <memory>

namespace Horo::Editor {
    class EditorModal;
    struct EditorGuiContext;

    /** @brief Creates a review window for one fenced recovery action.
     * @param context Borrowed GUI context. @param paths Paths to show. @param action Offered recovery.
     * @param confirm Existing workspace command, called only on confirmation.
     * @return Window ready for modal host admission.
     */
    [[nodiscard]] std::unique_ptr<EditorModal> MakePrefabApplyRecoveryModal(const EditorGuiContext &context,
                                                                            std::array<std::string, 2> paths,
                                                                            PrefabApplyRecoveryAction action,
                                                                            std::function<PrefabApplyRecoveryNotice()> confirm);

    /** @brief Creates a read-only comparison window.
     * @param context Borrowed GUI context. @param differences Retained comparison details.
     * @param keep Existing workspace command for retaining the draft.
     * @return Window ready for modal host admission.
     */
    [[nodiscard]] std::unique_ptr<EditorModal> MakePrefabExternalComparisonModal(
        const EditorGuiContext &context, std::shared_ptr<const PrefabExternalDifferences> differences, std::function<void()> keep);
}  // namespace Horo::Editor
