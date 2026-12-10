#pragma once

/** @file QueryCacheEntry.h @brief Shared retention metadata layout for budget admission and the Scene cache. */

#include "Horo/AI/AIIdentity.h"
#include "Horo/Foundation/Sha256.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace Horo::AI {
    struct QueryCacheDependency;
    struct QueryCapturedContext;
    struct QueryExecutionResult;

    namespace Detail {
        /** @brief One physical cache slot. Only the Scene cache constructs its retained payloads. */
        struct QueryCacheEntry final {
            QueryId query;
            Sha256Digest artifact;
            AgentHandle privateOwner;
            std::uint64_t entitySceneRevision{}; /**< Zero for a known footprint without typed Scene entities. */
            std::vector<QueryCapturedContext> contexts;
            std::vector<std::byte> canonicalInputs;
            std::vector<QueryCacheDependency> dependencies;
            std::shared_ptr<const QueryExecutionResult> result;
            std::size_t charge{};
        };
    }  // namespace Detail
}  // namespace Horo::AI
