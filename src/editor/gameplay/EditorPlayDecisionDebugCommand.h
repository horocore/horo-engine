#pragma once

/** @file EditorPlayDecisionDebugCommand.h @brief Debug requests and breakpoint identities for an exact live Agent handle. */

#include "Horo/AI/AIIdentity.h"
#include "Horo/AI/DecisionIdentity.h"
#include "Horo/Foundation/Sha256.h"

#include <cstdint>
#include <optional>

namespace Horo::Editor {
    /** @brief A node in one exact cooked graph occurrence. */
    struct EditorPlayDecisionBreakpoint final {
        AI::DecisionGraphAssetId graph;
        AI::DecisionNodeId node;
        std::uint32_t occurrence{};
        Sha256Digest planDigest; /**< Exact cooked closure that defines the occurrence and node. */
        bool operator==(const EditorPlayDecisionBreakpoint &) const = default;
    };

    /** @brief Owner-lane commands scoped to the current Editor Play inspection view. */
    enum class EditorPlayDecisionDebugAction : std::uint8_t {
        Pause,
        Step,
        Resume,
        SetBreakpoint,
        ClearBreakpoint
    };

    /** @brief One owner-lane request for the live Agent displayed by the inspector. */
    struct EditorPlayDecisionDebugCommand final {
        AI::AgentHandle agent;
        EditorPlayDecisionDebugAction action{};
        std::optional<EditorPlayDecisionBreakpoint> breakpoint;
    };
}  // namespace Horo::Editor
