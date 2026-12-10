#pragma once

/** @file DecisionWorkspaceNavigation.h @brief Fenced navigation requests for authored and live Decision diagnostics. */

#include "DecisionGraphDocumentFence.h"
#include "Horo/AI/AIIdentity.h"
#include "Horo/AI/DecisionIdentityValues.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace Horo::AI {
    class DecisionAssetValidationReport;
}

namespace Horo::Editor {
    /** @brief Available authored navigation targets within one verified compiler finding. */
    enum class DecisionDiagnosticDestination : std::uint8_t {
        BlackboardKey,
        SubtreeNode
    };

    /** @brief Exact immutable report row and destination selected in the current Decision document. */
    struct DecisionDiagnosticFindingRequest final {
        DecisionGraphDocumentFence fence;
        std::weak_ptr<const AI::DecisionAssetValidationReport> report;
        std::size_t finding{};
        DecisionDiagnosticDestination destination{DecisionDiagnosticDestination::BlackboardKey};
    };

    /** @brief Exact typed entity navigation issued for the on-screen Decision problem. */
    struct PlayDecisionNavigationRequest final {
        std::uint64_t tick{};
        AI::AgentId agent;
        Runtime::EntityRef entity;
    };

    /** @brief Exact runtime report and semantic source target selected from the Game panel. */
    struct PlayDecisionGraphNavigationRequest final {
        Runtime::SceneRuntimeId scene;
        std::uint64_t tick{};
        AI::AgentId agent;
        AI::DecisionGraphAssetId graph;
        AI::DecisionNodeId node;
    };
}  // namespace Horo::Editor
