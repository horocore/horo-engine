#pragma once

/** @file PCGWorkspaceTypes.h @brief PCG workspace presentation and typed user intents. */

#include "Horo/Editor/PCGDocumentTypes.h"
#include "Horo/Editor/PCGPreviewSnapshot.h"
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/PCG/PCGGraphAsset.h"
#include "Horo/PCG/PCGNodeCatalog.h"

#include <cstdint>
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

    /** @brief Presentation position in unscaled graph coordinates; never serialized in source. */
    struct PCGNodePlacement final {
        PCG::NodeId node;
        Math::Vec2 position;
    };

    /** @brief Bounded per-session workspace state, separate from source and semantic history. */
    struct PCGCanvasState final {
        std::vector<PCGNodePlacement> placements;
        std::vector<PCG::NodeId> selection;
        Math::Vec2 pan;
        float zoom{1.0F};
        std::string filter;
        std::optional<PCG::NodeId> connectingNode;
        std::optional<PCG::PinId> connectingPin;
        std::optional<PCG::NodeId> draggingNode;
        Math::Vec2 dragOrigin;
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
    /** @brief Closed canvas actions; semantic actions always use the canonical executor. */
    enum class PCGEditorAction : std::uint8_t {
        Present,
        CreateNode,
        RemoveSelection,
        Connect,
        Disconnect,
        Undo,
        Redo,
        Save,
        ApplyProperties,
        PreviewRefresh,
        PreviewCancel
    };

    /** @brief One exact-frame intent. Connection gestures submit no document operations until completion. */
    struct PCGEditorRequest final {
        PCGEditorAction action{};
        PCGDocumentCommand fence;
        PCGCanvasState presentation;
        PCG::NodeTypeId type;
        PCG::NodeId sourceNode;
        PCG::NodeId targetNode;
        PCG::PinId sourcePin;
        PCG::PinId targetPin;
        PCG::EdgeId edge;
        std::optional<PCGGraphAuthoringDraft> authoring;
    };
}  // namespace Horo::Editor
