#pragma once

/** @file PCGEditorRequest.h @brief Fenced canvas requests shared with workspace command routing. */

#include "Horo/Editor/PCGDocumentSessionId.h"
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/PCG/PCGIdentity.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Editor {
    struct PCGGraphAuthoringDraft;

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

    /** @brief Exact document and catalog admission for a canvas intent. */
    struct PCGEditorCommandFence final {
        DocumentSessionId session;
        std::uint64_t expectedRevision{};
        std::uint64_t catalogRevision{};
        bool canEdit{};
        CancellationToken cancellation;
    };

    /** @brief One exact-frame intent. Connection gestures submit no document operations until completion. */
    struct PCGEditorRequest final {
        PCGEditorAction action{};
        PCGEditorCommandFence fence;
        PCGCanvasState presentation;
        PCG::NodeTypeId type;
        PCG::NodeId sourceNode;
        PCG::NodeId targetNode;
        PCG::PinId sourcePin;
        PCG::PinId targetPin;
        PCG::EdgeId edge;
        std::shared_ptr<const PCGGraphAuthoringDraft> authoring; /**< Immutable draft captured only by Apply Properties. */
    };
}  // namespace Horo::Editor
