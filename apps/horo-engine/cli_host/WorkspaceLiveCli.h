#pragma once

/** @file WorkspaceLiveCli.h @brief Headless terminal adapter for a live, explicitly selected Editor. */

#include "Horo/Cli/CliDispatcher.h"

#include <array>
#include <optional>

namespace Horo::Application::Internal {
    /** @brief Describes the live workspace command inventory. @return Inert Scene query and proposal descriptors. */
    [[nodiscard]] std::array<Cli::CliCommandDescriptor, 2> DescribeWorkspaceLiveCommands();

    /** @brief Binds a recognized live workspace command. @param descriptor Accepted host descriptor.
     * @return A registration for a workspace command, or no registration for another command family.
     */
    [[nodiscard]] std::optional<Cli::CliCommandAdapterRegistration> BindWorkspaceLiveCommand(
        const Cli::CliCommandDescriptor &descriptor);
}  // namespace Horo::Application::Internal
