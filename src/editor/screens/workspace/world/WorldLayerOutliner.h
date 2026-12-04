#pragma once

/** @file WorldLayerOutliner.h
 * @brief Read-only world-layer presentation emitting revision-fenced authoring intent.
 */

#include "Horo/Editor/EditorGuiContext.h"
#include "editor/document/WorldLayerIntent.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace Horo::Editor {
    /** @brief Read-only layer data from one immutable world publication. */
    struct WorldLayerOutlinerFrame final {
        WorldDocumentFence fence;
        std::shared_ptr<const std::vector<WorldStreaming::WorldLayerDescriptor>> layers; /**< Retains the publication's layer storage. */
        const WorldLayerOutlinerFilter &layerFilter;
        std::optional<WorldStreaming::StreamingLayerId> currentLayer;
        std::size_t layerUndoCount{};
        std::size_t layerRedoCount{};
    };

    /** @brief Draws shared themed controls for exact authored order, filtering and current context.
     * @param frame Layer data for the current publication with a valid layer lease. @param context Localized GUI services.
     * @return At most one typed intent; no document or history mutation occurs in drawing.
     */
    [[nodiscard]] WorldLayerIntent DrawWorldLayerOutliner(const WorldLayerOutlinerFrame &frame, const EditorGuiContext &context);
}  // namespace Horo::Editor
