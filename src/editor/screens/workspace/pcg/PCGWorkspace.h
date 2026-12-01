#pragma once

/** @file PCGWorkspace.h @brief PCG canvas validation, edit preparation and catalog composition. */

#include "PCGWorkspaceTypes.h"
#include "Horo/Foundation/Result.h"
#include "Horo/PCG/PCGNodeCatalog.h"

#include <span>
#include <vector>

namespace Horo::Editor {
    /** @brief Composes validation-only repository schemas without activating evaluators or selecting a backend.
     * @return Catalog and canonical payload recipes, or a typed composition failure. */
    [[nodiscard]] Result<PCGEditorCatalog> CreatePCGEditorCatalog();
    /** @brief Composes the same canonical schemas with explicit host execution grants.
     * @param grantedCapabilities Exact interactive-host grants; no execution capability is inferred or added.
     * @return Source support, palette and immutable schemas from one catalog publication, or composition failure. */
    [[nodiscard]] Result<PCGEditorCatalog> CreatePCGEditorCatalog(PCG::PCGCapabilitySet grantedCapabilities);

    /** @brief Synchronizes presentation after an immutable publication, dropping stale semantic references.
     * @param document Existing projection. @param snapshot Current canonical lease. */
    void RefreshPCGCanvas(PCGWorkspaceDocument &document, const PCGDocumentSnapshot &snapshot);
    /** @brief Cancels workspace-only gestures, restoring the drag origin without source/history changes.
     * @param state Workspace-owned gesture state. */
    void CancelPCGCanvasGesture(PCGCanvasState &state);
    /** @brief Checks finite, bounded presentation against one source without mutating either.
     * @param state Detached presentation intent. @param source Exact immutable source.
     * @return Zero-mutation validation result. */
    [[nodiscard]] Result<void> ValidatePCGCanvas(const PCGCanvasState &state, const PCG::PCGGraphAsset &source);
    /** @brief Expands one edit into a bounded canonical transaction with stable fresh identities.
     * @param request Fenced typed intent. @param source Current immutable source. @param palette Host recipes.
     * @return Complete operations or rejection; validation/publication remains document-owned. */
    [[nodiscard]] Result<PCGDocumentCommand> PreparePCGEdit(const PCGEditorRequest &request, const PCG::PCGGraphAsset &source,
                                                            std::span<const PCGPaletteEntry> palette);
}  // namespace Horo::Editor
