#pragma once

/** @file UiCanvasPreview.h
 * @brief Session-owned device preview and deterministic visual layout gestures.
 */
#include "Horo/Editor/UiCanvasDocument.h"
#include "Horo/Editor/UiInspectorResources.h"
#include "Horo/Runtime/Ui/UiDiagnostics.h"
#include "Horo/Runtime/Ui/UiFocusGraph.h"
#include "Horo/Runtime/Ui/UiLayout.h"
#include "Horo/Runtime/Ui/UiPresentationProfiles.h"
#include "UiCanvasPreviewTypes.h"

namespace Horo::Editor {
    /** @brief Resolve device evidence and run the Runtime UI layout authority outside draw work.
     * @param source Canonical immutable authored document. @param state Session preview values.
     * @param ownership Exact document workspace incarnation, isolated from game runtime ownership.
     * @param resources Pinned assets for selected locale variants and optional committed styles.
     * @param problem Optional retained diagnostic. Reset on every evaluation; filled only for a supported Runtime UI failure.
     * @param styleProblem Optional exact rejected override ID; reset before every evaluation.
     * @return Evaluated boxes or the original typed resolution/layout failure.
     */
    [[nodiscard]] Result<UiCanvasPreview> BuildUiCanvasPreview(const Runtime::Ui::UiDocument &source, const UiCanvasPreviewState &state,
                                                               DocumentInstanceId ownership,
                                                               const UiInspectorResourceSnapshot *resources = nullptr,
                                                               std::optional<Runtime::Ui::UiDiagnosticRecord> *problem = nullptr,
                                                               Runtime::Ui::UiStylePropertyId *styleProblem = nullptr);

    /** @brief Queries automatic cardinal neighbors without moving focus or adopting a live presentation.
     * @param preview Evaluated workspace preview, borrowed on its owner thread outside drawing.
     * @param selection Exact stable ID in this preview.
     * @return Stable automatic links or a typed unavailable, stale or layout error.
     */
    [[nodiscard]] Result<Runtime::Ui::UiFocusNeighborLinks> PreviewUiCanvasNeighbors(const UiCanvasPreview &preview,
                                                                                     Runtime::Ui::UiElementId selection);

    /** @brief Convert a completed logical drag into one canonical presentation transaction.
     * @param element Current authored element. @param box Actual preview box at gesture start.
     * @param delta Signed logical drag, independent of DPI and zoom. @param state Current tool and snap policy.
     * @return Owned command preserving unrelated typed presentation, or an invalid/overflow failure.
     */
    [[nodiscard]] Result<UiCanvasSetPresentation> PrepareUiCanvasLayoutGesture(const Runtime::Ui::UiDocumentElement &element,
                                                                               Runtime::Ui::UiLogicalRect box,
                                                                               Runtime::Ui::UiLogicalPoint delta,
                                                                               Runtime::Ui::UiLogicalExtent parentExtent,
                                                                               const UiCanvasPreviewState &state);
    /** @brief Execute a completed visual gesture under source and selection-publication fences.
     * @param owner Canonical session. @param state Exact gesture source state.
     * @param expectedSelection Captured selection publication. @param currentSelection Current workspace publication.
     * @param command Complete canonical presentation edit.
     * @return Typed stale/closed failure or the single canonical transaction result.
     */
    [[nodiscard]] Result<void> ExecuteUiCanvasLayoutGesture(UiCanvasDocument &owner, UiCanvasDocumentStateId state,
                                                            std::uint64_t expectedSelection, std::uint64_t currentSelection,
                                                            const UiCanvasSetPresentation &command);
}  // namespace Horo::Editor
