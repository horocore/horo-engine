#pragma once

/** @file QueryContextProviderAccess.h @brief Borrowed query context registry and host capability values. */

#include "Horo/AI/AISceneModel.h"

namespace Horo::AI {
    class QueryContextProviderRegistry;

    /** @brief Host-owned registry and explicit capabilities for one context capture consumer. */
    struct QueryContextProviderAccess final {
        const QueryContextProviderRegistry *registry{}; /**< Borrowed for the lifetime of the composed consumer. */
        AiCapabilitySet capabilities;
    };
}  // namespace Horo::AI
