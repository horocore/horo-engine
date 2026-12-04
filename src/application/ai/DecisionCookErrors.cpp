#include "Horo/Application/DecisionCookErrors.h"

namespace Horo::Application {
    namespace DecisionCookErrors {
        const ErrorCodeDescriptor Invalid{
            .domain = ErrorDomainId{"horo.ai.cook"},
            .code = ErrorCode{"ai.cook.invalid"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "Decision cook inputs, bounds, source family or publication authority are incomplete.",
            .remediationHint = "Supply real pinned graph files and the host schema/package/read fence before cooking.",
            .userActionable = true,
        };
        const ErrorCodeDescriptor Stale{
            .domain = ErrorDomainId{"horo.ai.cook"},
            .code = ErrorCode{"ai.cook.stale"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "A captured decision source or executable provider generation is no longer current.",
            .remediationHint = "Capture current immutable files, schemas and admitted provider generations, then retry.",
            .userActionable = true,
        };
        const ErrorCodeDescriptor Cancelled{
            .domain = ErrorDomainId{"horo.ai.cook"},
            .code = ErrorCode{"ai.cook.cancelled"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "Decision cooking was cancelled before publication.",
            .remediationHint = "Retry with a live operation when the host is ready.",
            .userActionable = true,
        };
    }  // namespace DecisionCookErrors
}  // namespace Horo::Application
