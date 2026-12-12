#include "Horo/AI/QueryResultCacheLimits.h"

#include "Horo/AI/AIErrors.h"
#include "QueryCacheEntry.h"

namespace Horo::AI {
    /** @copydoc QueryResultCacheLimits::ValidateRetentionLimits */
    Result<void> QueryResultCacheLimits::ValidateRetentionLimits() const {
        if (!WithinHardLimits() || maximumBytes < sizeof(Detail::QueryCacheEntry))
            return Result<void>::Failure(MakeError(AIErrors::EnvironmentQueryLimitExceeded));
        return Result<void>::Success();
    }
}  // namespace Horo::AI
