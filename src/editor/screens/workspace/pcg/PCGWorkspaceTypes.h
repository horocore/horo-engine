#pragma once

/** @file PCGWorkspaceTypes.h @brief PCG document and immutable catalog projections. */

#include "PCGEditorRequest.h"
#include "Horo/Editor/PCGDocumentTypes.h"
#include "Horo/Editor/PCGPreviewSnapshot.h"
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/PCG/PCGGraphAsset.h"
#include "Horo/PCG/PCGNodeCatalog.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Horo::Editor {
    inline constexpr std::string_view PCGGraphPanelId = "horo.pcg_graph";

    /** @brief Inert host-provided creation recipe; identities are allocated by the command adapter. */
    struct PCGPaletteEntry final {
        PCG::PCGCpuNodeKind kind{};
        PCG::PCGGraphNode prototype;
        std::string labelKey;
    };

    /** @brief Explicit editor composition; source support and creation recipes share one catalog generation. */
    struct PCGEditorCatalog final {
        PCGDocumentCatalog document;
        std::vector<PCGPaletteEntry> palette;
        PCG::PCGNodeCatalogSnapshot schemas;
    };

    /** @brief Immutable source lease plus workspace-only presentation and actionable failure. */
    struct PCGWorkspaceDocument final {
        PCGDocumentSnapshot snapshot;
        PCGCanvasState canvas;
        std::optional<Error> error;
        PCGPreviewSnapshot preview;
        Math::Aabb previewRegion{{-8, -8, -8}, {8, 8, 8}};
        bool previewAvailable{};
    };
}  // namespace Horo::Editor
