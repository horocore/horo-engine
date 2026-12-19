#pragma once

/** @file PCGWorkspace.h @brief PCG canvas validation, edit preparation and catalog composition. */

#include "Horo/Foundation/Result.h"
#include "Horo/PCG/PCGNodeCatalog.h"
#include "PCGWorkspaceTypes.h"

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

    /** @brief Resolves the workspace catalog supplied by the host.
     * @param catalog Borrowed immutable composition, or null when the host supplies no recipes or capabilities.
     * @return Borrowed composition or the inert initial document catalog. */
    [[nodiscard]] const PCGEditorCatalog &PCGWorkspaceCatalog(const PCGEditorCatalog *catalog) noexcept;
    /** @brief Fences a canvas or inspector request to its projected source and catalog.
     * @param snapshot Exact document projection. @param canEdit Writable authoring grant for the route.
     * @return Detached admission data for the next command. */
    [[nodiscard]] PCGEditorCommandFence CapturePCGEditorCommandFence(const PCGDocumentSnapshot &snapshot, bool canEdit);
    /** @brief Begins a document command with the same admission and cancellation as the canvas intent.
     * @param fence Expected active source and editor grant. @return Fenced command with no semantic operations. */
    [[nodiscard]] PCGDocumentCommand MakePCGDocumentCommand(const PCGEditorCommandFence &fence);

    /** @brief Synchronizes presentation after an immutable publication, dropping stale semantic references.
     * @param document Existing projection. @param snapshot Current canonical lease. */
    void RefreshPCGCanvas(PCGWorkspaceDocument &document, const PCGDocumentSnapshot &snapshot);
    /** @brief Brings the first selected node to the canvas origin, reducing zoom only when pan would exceed its bounds.
     * @param state Valid workspace presentation. Empty selection leaves the view unchanged. */
    void FocusPCGSelection(PCGCanvasState &state) noexcept;
    /** @brief Applies bounded zoom while keeping the graph under the pointer stationary where pan permits.
     * @param state Valid workspace presentation. @param pivot Pointer offset from the canvas origin.
     * @param zoom Requested absolute zoom. */
    void ZoomPCGCanvas(PCGCanvasState &state, Math::Vec2 pivot, float zoom) noexcept;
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
