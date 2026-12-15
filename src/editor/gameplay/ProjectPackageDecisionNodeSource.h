#pragma once

/** @file ProjectPackageDecisionNodeSource.h @brief Owner-thread acquisition of published Decision node leases. */

#include "Horo/Foundation/Result.h"

#include <functional>
#include <memory>
#include <vector>

namespace Horo::AI {
    class DecisionNodeGeneration;
}

namespace Horo::Editor {
    /** @brief Reacquires the published package role's exact revocable Decision leases on the project owner lane.
     * The callback borrows the package owner and retains leases only through its returned value. */
    using ProjectPackageDecisionNodeSource = std::function<Result<std::vector<std::shared_ptr<const AI::DecisionNodeGeneration>>>()>;
}  // namespace Horo::Editor
