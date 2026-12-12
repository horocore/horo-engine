#pragma once

/** @file AiAgentInspection.h
 * @brief Owned observations for inspecting a specific Scene and agent generation.
 */

#include "Horo/AI/AIIdentity.h"
#include "Horo/AI/AITaskLifecycle.h"
#include "Horo/AI/BlackboardInstance.h"
#include "Horo/AI/DecisionStepTrace.h"
#include "Horo/AI/PerceptionDescriptorRegistry.h"
#include "Horo/AI/PerceptionMemory.h"
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Horo::AI {
    /** @brief Read disposition of one key in a detached, permission-filtered inspector snapshot. */
    enum class AiInspectionValueStatus : std::uint8_t {
        Redacted,
        Unset,
        Present,
        Unavailable
    };

    /** @brief One schema-typed inspector row. Denied, missing, opaque and revoked values carry no payload. */
    struct AiInspectionBlackboardRow final {
        BlackboardKeyId key;
        BlackboardValueKind kind;
        BlackboardValueCardinality cardinality;
        AiInspectionValueStatus status;
        std::optional<BlackboardValue> value;
    };

    /** @brief Typed failure identity with no message, diagnostic payload, or provider-owned cause. */
    struct AiInspectionFailure final {
        ErrorDomainId domain;
        ErrorCode code;
    };

    /** @brief Bounded copied task observation with no authority to resume or cancel work. */
    struct AiInspectionTask final {
        TaskId definition;
        TaskHandle occurrence;
        AiTaskState state;
        std::optional<AiInspectionFailure> failure;
    };

    /** @brief Memory identification and fixed-time age without sensory payloads or coordinates. */
    struct AiInspectionStimulus final {
        PerceptionMemoryKey key;
        std::uint64_t firstSensedTick{};
        std::uint64_t lastSensedTick{};
        double ageSeconds{};
        bool sensed{};
    };

    /** @brief Read-only metadata and liveness of one admitted Perception provider instance. */
    struct AiInspectionSenseProvider final {
        SenseTypeId sense;
        PerceptionDescriptorOrigin origin;            /**< Stable provider identity, contribution family and contract version. */
        PerceptionCapabilitySet requiredCapabilities; /**< Requirements of the registered sense and its stimulus. */
        bool available{};                             /**< Active for this agent when the inspection was captured. */
    };

    /** @brief Entirely owned inspection data scoped to an exact Scene and agent generation. */
    struct AiAgentInspectionSnapshot final {
        static constexpr std::size_t MaximumDecisionTasks = 32;
        AgentHandle agent;
        Runtime::EntityRef owner;
        std::uint64_t sceneRevision{};
        std::uint64_t decisionTick{}; /**< Zero until this Scene's scheduler publishes a completed report. */
        BlackboardInstanceBinding blackboard;
        std::uint64_t blackboardRevision{};
        std::vector<AiInspectionBlackboardRow> keys;
        std::optional<AiInspectionTask> task;
        std::vector<DecisionActiveTask> decisionTasks;
        std::size_t omittedDecisionTasks{};
        std::optional<AiInspectionFailure> decisionFailure;
        std::vector<AiInspectionStimulus> stimuli;
        std::optional<AiInspectionFailure> perceptionFailure;
        std::vector<AiInspectionSenseProvider> senseProviders;
        std::size_t perceptionProjectionDrops{}; /**< Capacity drops from the last synchronized projection. */
        std::size_t perceptionEventDrops{};      /**< Invalid, stale or filtered Gameplay deliveries from the last sensing tick. */
    };
}  // namespace Horo::AI
