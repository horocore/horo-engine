#pragma once
#include "Horo/AI/DecisionGraphCompiler.h"

namespace Horo::AI::Detail {
    struct DecisionClosureLayout final {
        std::vector<DecisionCallOccurrence> occurrences;
        DecisionStorageRequirements storage;
    };

    /** @brief Applies the same memory ceilings and provider guarantees during compilation and encoding. */
    [[nodiscard]] Result<void> ValidateDecisionMemoryBudget(const DecisionStorageRequirements &storage,
                                                            const DecisionCompilationLimits &limits);

    [[nodiscard]] Result<DecisionClosureLayout> BuildDecisionClosureLayout(std::span<const DecisionCompiledGraph> graphs, std::size_t root,
                                                                           const DecisionCompilationLimits &limits);
}  // namespace Horo::AI::Detail
