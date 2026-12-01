#pragma once

/** @file ExternalProcess.h @brief Native process runner for POSIX and Windows. */
#include "Horo/Platform/ExternalProcessContract.h"

namespace Horo {
    /** @brief Native POSIX/Windows implementation with process-tree cancellation.
     * @details POSIX children start in their own process group with an unblocked signal mask and default
     * SIGINT, SIGTERM and SIGPIPE dispositions. Host presentation/cancellation signal suppression stays in the host.
     */
    class NativeExternalProcessRunner final : public IExternalProcessRunner {
    public:
        /** @copydoc IExternalProcessRunner::Run */
        [[nodiscard]] Result<ExternalProcessResult> Run(const ExternalProcessRequest &request,
                                                        const CancellationToken &cancellation) override;
    };
}  // namespace Horo
