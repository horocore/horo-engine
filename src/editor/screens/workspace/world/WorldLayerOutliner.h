#pragma once

/** @file WorldLayerOutliner.h
 * @brief Read-only world-layer presentation emitting revision-fenced authoring intent.
 */

#include "Horo/Editor/EditorGuiContext.h"
#include "editor/document/WorldLayerIntent.h"

namespace Horo::Editor {
    /** @brief Draws shared themed controls for exact authored order, filtering and current context.
     * @param snapshot Current immutable owner publication. @param context Localized GUI services.
     * @return At most one typed intent; no document or history mutation occurs in drawing.
     */
    [[nodiscard]] WorldLayerIntent DrawWorldLayerOutliner(const PartitionedWorldSnapshot &snapshot, const EditorGuiContext &context);
}  // namespace Horo::Editor
