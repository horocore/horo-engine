#pragma once

/** @file SaveCliHost.h
 * @brief Capability-scoped commands for a host-admitted external Save directory.
 */

#include "Horo/Cli/CliDispatcher.h"

namespace Horo::Application::Internal {
    /** @brief Describes bounded read-only Save commands without activating file access.
     * @return Inert descriptors for the native headless registry.
     */
    [[nodiscard]] std::vector<Cli::CliCommandDescriptor> DescribeSaveCommands();

    /** @brief Builds the executable adapters for the advertised Save commands.
     * @return Registrations borrowing no directory authority until explicit invocation.
     */
    [[nodiscard]] std::vector<Cli::CliCommandAdapterRegistration> MakeSaveCommandAdapters();
}  // namespace Horo::Application::Internal
