#pragma once

/** @file WorkspaceLiveCli.h @brief Headless terminal adapter for a live, explicitly selected Editor. */

#include "Horo/Cli/CliDispatcher.h"

namespace Horo::Application::Internal {
    /** @brief Sends a bounded Scene query or proposal to the explicitly selected Editor.
     * @return Exact Editor reply as a structured-output field, or a typed connection or request error.
     */
    [[nodiscard]] Result<Cli::CliCommandResult> RunWorkspaceLiveCommand(const Cli::CliCommandRequest &request,
                                                                        const Cli::CliExecutionContext &context, bool propose);
}  // namespace Horo::Application::Internal
