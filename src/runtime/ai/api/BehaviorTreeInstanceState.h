#pragma once

#include "Horo/AI/BehaviorTreeRuntime.h"

namespace Horo::AI {
    /** @brief Owner-only state for one admitted control node. */
    struct BehaviorTreeInstance::NodeState final {
        /** @brief Trace-only identity and outcome after a loop releases its completed iteration. */
        struct YieldedOutcome final {
            std::uint64_t tick{};
            TaskHandle handle{};
            AiTaskState status{AiTaskState::Idle};
        };

        AiTaskState status{AiTaskState::Idle};
        std::size_t cursor{};
        std::uint32_t iterations{};
        std::uint64_t startedTick{};
        std::uint64_t completedTick{};
        bool cooldownSet{};
        std::uint64_t checkedEvaluation{};
        bool condition{};
        std::optional<AiTaskLifecycle> task;
        AiTaskContinuation continuation;
        YieldedOutcome yielded;

        /** @brief Copies a task identity without retaining its continuation or operation context. */
        [[nodiscard]] TaskHandle TraceHandle() const noexcept {
            const auto *context = task ? task->Context() : nullptr;
            return context ? context->task : TaskHandle{};
        }
    };

    /** @brief Owner-only service clock and blackboard revision fence. */
    struct BehaviorTreeInstance::ServiceState final {
        std::uint64_t tick{};
        std::uint64_t revision{};
        bool active{};
    };

    /** @brief Bounded iterative traversal frame. */
    struct BehaviorTreeInstance::Frame final {
        std::size_t node{};
        std::size_t nextChild{};
        bool entered{};
    };

}  // namespace Horo::AI
