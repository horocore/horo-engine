#pragma once

/** @file EditorPlayInspection.h @brief Detached agent observations and AI policy for Editor Play presentation. */

#include "EditorPlayInspectionState.h"
#include "Horo/AI/AIIdentity.h"
#include "Horo/AI/AITaskSchedulerSettings.h"
#include "Horo/AI/QueryResultCacheLimits.h"
#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace Horo::AI {
    struct AiAgentInspectionSnapshot;
    class DecisionStepTrace;
}  // namespace Horo::AI

namespace Horo::Editor {
    /** @brief Copied Navigation registration for the exact selected Play entity. */
    struct EditorPlayAgentNavigation final {
        std::uint64_t profile{};
        std::uint64_t filter{};
        bool enabled{};
    };

    /** @brief Effective Decision debugging mode for the active Play Scene. */
    enum class EditorPlayDecisionDebugAccess : std::uint8_t {
        ReadOnly,
        DeniedByProject,
        ControlsGranted
    };

    /** @brief Live EQS source availability and project permission before exact query selection. */
    enum class EditorPlayQueryInspectionAccess : std::uint8_t {
        NoLiveSource,
        DeniedByProject,
        AllowedByProject
    };

    /** @brief The cooked Decision timing contract selected for the active Play Scene. */
    enum class EditorPlayDecisionTiming : std::uint8_t {
        Deterministic,
        ExternalFeedback,
        ReactivePerception,
        AdaptiveQueries,
        SimulationRelevance
    };

    /** @brief Scheduler budgets and development permissions admitted by the active Play Scene. */
    struct EditorPlayAiPolicy final {
        AI::AiTaskSchedulerSettings scheduler;
        std::size_t perceptionLimit{};
        std::optional<std::size_t> scenePerceptionWork;
        std::size_t queryLimit{};
        std::optional<AI::QueryResultCacheLimits> queryCache;
        EditorPlayDecisionDebugAccess debugAccess{EditorPlayDecisionDebugAccess::ReadOnly};
        EditorPlayQueryInspectionAccess queryInspectionAccess{EditorPlayQueryInspectionAccess::NoLiveSource};
        std::optional<EditorPlayDecisionTiming> decisionTiming;
    };

    /** @brief Copies the host's reload capability for one selected authored controller in Play. */
    struct EditorPlayDecisionReloadRequest final {
        Runtime::EntityRef owner;
        AI::AgentHandle agent;
        AI::ControllerTypeId controller;
        Assets::AssetId artifact;
        Sha256Digest currentPlan;
        bool operator==(const EditorPlayDecisionReloadRequest &) const = default;

        /** @brief Compares the selected controller scope across a successful plan replacement. */
        [[nodiscard]] bool SameTarget(const EditorPlayDecisionReloadRequest &other) const noexcept {
            return owner == other.owner && agent == other.agent && controller == other.controller && artifact == other.artifact;
        }
    };

    /** @brief Product-facing status of an explicit cooked Decision reload. */
    enum class EditorPlayDecisionReloadState : std::uint8_t {
        Queued,
        Applied,
        AlreadyCurrent,
        Rejected
    };

    /** @brief Detached outcome for the originally submitted Play controller capability. */
    struct EditorPlayDecisionReloadOutcome final {
        EditorPlayDecisionReloadRequest request;
        EditorPlayDecisionReloadState state{EditorPlayDecisionReloadState::Queued};
        std::optional<ErrorCode> error;
    };

    /** @brief Owned observations captured for the exact Play Scene and agent. */
    struct EditorPlayAgentInspection final {
        Runtime::EntityRef owner;
        AI::AgentHandle agent;
        std::uint64_t tick{};
        std::shared_ptr<const AI::AiAgentInspectionSnapshot> snapshot;
        std::optional<EditorPlayAgentNavigation> navigation;
        std::shared_ptr<const AI::DecisionStepTrace> decisionTrace;
    };
}  // namespace Horo::Editor
