#pragma once

/** @file WorkspaceLiveCli.h @brief Headless terminal adapter for a live, explicitly selected Editor. */

#include "Horo/Cli/CliDispatcher.h"

#include <array>
#include <iosfwd>
#include <optional>
#include <span>
#include <string_view>

namespace Horo::Application::Internal {
    /** @brief Describes the live workspace command inventory. @return Inert Scene query and proposal descriptors. */
    [[nodiscard]] std::array<Cli::CliCommandDescriptor, 2> DescribeWorkspaceLiveCommands();

    /** @brief Binds a recognized live workspace command. @param descriptor Accepted host descriptor.
     * @return A registration for a workspace command, or no registration for another command family.
     */
    [[nodiscard]] std::optional<Cli::CliCommandAdapterRegistration> BindWorkspaceLiveCommand(
        const Cli::CliCommandDescriptor &descriptor);

    /** @brief Recognizes the workspace command family, including invalid requests within it.
     * @param arguments Native arguments after the executable name.
     * @return Whether this composition owns the invocation.
     */
    [[nodiscard]] bool IsWorkspaceLiveInvocation(std::span<const std::string_view> arguments) noexcept;

    /** @brief Runs the live workspace request using only the local client composition.
     * @param arguments Native workspace arguments after the executable name.
     * @param output Command output.
     * @param diagnostics Diagnostic stream.
     * @param terminal Whether human output is attached to a terminal.
     * @param admissionFailure Optional earlier native argument conversion failure.
     * @return Stable native CLI exit code.
     */
    [[nodiscard]] int RunWorkspaceLiveCli(std::span<const std::string_view> arguments, std::ostream &output,
                                         std::ostream &diagnostics, bool terminal,
                                         std::optional<Error> admissionFailure = std::nullopt);
}  // namespace Horo::Application::Internal
