#pragma once

/** @file NativeCliAdmission.h @brief Shared argument admission and terminal error presentation. */

#include "Horo/Cli/CliDispatcher.h"
#include "Horo/Cli/CliOptionParser.h"
#include "Horo/Foundation/ModuleDescriptor.h"
#include "Horo/Hosts/ErrorTranslation.h"

#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Horo::Application::Internal {
    /** @brief Inert CLI error descriptors and their exact terminal exit mappings. */
    struct NativeCliErrorCatalog final {
        std::vector<ModuleDescriptor> modules;
        std::vector<Hosts::ErrorMapping> mappings;
    };

    /** @brief Describes native CLI errors shared by compositions. @return Owned catalog for feature-specific extension. */
    [[nodiscard]] NativeCliErrorCatalog DescribeNativeCliErrors();

    /** @brief Provides the command identity used for an error before parsing admits a command. */
    [[nodiscard]] Cli::CliCommandDescriptor NativeCliInvocationDescriptor();

    /** @brief Selects the output envelope even if argv cannot be parsed.
     * @param arguments Raw arguments after the executable name.
     * @return The most recent recognized output mode before an option terminator.
     */
    [[nodiscard]] Cli::CliProgressOutputMode RequestedNativeCliOutputMode(std::span<const std::string_view> arguments) noexcept;

    /** @brief Retains native conversion and registry failures ahead of ordinary parser diagnostics.
     * @param arguments Arguments in the composition's accepted spelling.
     * @param registry The composition's typed registry or its creation failure.
     * @param context Borrowed parser capabilities and terminal facts.
     * @param admissionFailure Optional earlier native argument conversion failure.
     * @return Exact parsed request or its original failure.
     */
    [[nodiscard]] Result<Cli::CliCommandRequest> ParseNativeCliRequest(std::span<const std::string_view> arguments,
                                                                       const Result<Cli::CliCommandRegistry> &registry,
                                                                       const Cli::CliParserContext &context,
                                                                       std::optional<Error> admissionFailure);
}  // namespace Horo::Application::Internal
