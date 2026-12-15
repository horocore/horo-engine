#pragma once

/** @file PCGGraphView.h @brief Graphical composition of the Editor PCG workspace model. */

#include "Horo/PCG/PCGNodeCatalog.h"
#include "PCGWorkspaceTypes.h"

#include <memory>
#include <optional>
#include <span>

namespace Horo::Editor {
    class ILocalizationService;
    class IWorkspacePanel;
    struct PCGAuthoringInspectorState;

    namespace Theme {
        struct Fonts;
    }

    /** @brief Creates the graph panel without starting a document session.
     * @return Inert panel ready for workspace registration. */
    [[nodiscard]] std::shared_ptr<IWorkspacePanel> CreatePCGGraphWorkspacePanel();

    /** @brief Draws the graph from its immutable source and current workspace projection.
     * @param document Exact source projection. @param palette Host creation recipes.
     * @param localization Shared catalog. @param fonts Shared typography.
     * @param schemas Optional exact host schemas. @param inspector Optional workspace presentation buffers.
     * @return Fenced input intent, or no change for an idle frame. */
    [[nodiscard]] std::optional<PCGEditorRequest> DrawPCGGraphEditor(const PCGWorkspaceDocument &document,
                                                                     std::span<const PCGPaletteEntry> palette,
                                                                     const ILocalizationService &localization, const Theme::Fonts &fonts,
                                                                     const PCG::PCGNodeCatalogSnapshot *schemas = nullptr,
                                                                     PCGAuthoringInspectorState *inspector = nullptr);
}  // namespace Horo::Editor
