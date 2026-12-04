#include "NativeCliAdmission.h"

#include "Horo/Cli/CliErrors.h"

#include <array>
#include <utility>

namespace Horo::Application::Internal {
    /** @copydoc DescribeNativeCliErrors */
    NativeCliErrorCatalog DescribeNativeCliErrors() {
        using namespace Cli;
        using enum Hosts::ExitCategory;
        const std::array standardErrors{
            std::pair{&CliErrors::DescriptorInvalid, Invariant},
            std::pair{&CliErrors::RegistryCapacityExceeded, Invariant},
            std::pair{&CliErrors::CommandPathDuplicate, Invariant},
            std::pair{&CliErrors::OptionNameDuplicate, Invariant},
            std::pair{&CliErrors::OptionSchemaIncompatible, Invariant},
            std::pair{&CliErrors::OutputSchemaIncompatible, Invariant},
            std::pair{&CliErrors::CapabilityUnauthorized, Permission},
            std::pair{&CliErrors::HostUnsupported, Capability},
            std::pair{&CliErrors::ContractVersionIncompatible, Capability},
            std::pair{&CliErrors::ParserPolicyInvalid, Invariant},
            std::pair{&CliErrors::CommandUnknown, Usage},
            std::pair{&CliErrors::ParseFailed, Usage},
            std::pair{&CliErrors::InputModeUnsupported, Usage},
            std::pair{&CliErrors::InputCapacityExceeded, Usage},
            std::pair{&CliErrors::InteractiveInputUnavailable, Usage},
            std::pair{&CliErrors::DispatchRegistrationInvalid, Invariant},
            std::pair{&CliErrors::CommandUnavailable, Capability},
            std::pair{&CliErrors::SideEffectUnauthorized, Permission},
            std::pair{&CliErrors::ExecutionContextInvalid, Invariant},
            std::pair{&CliErrors::ExecutionCancelled, Cancelled},
            std::pair{&CliErrors::ExecutionTimedOut, Timeout},
            std::pair{&CliErrors::ExecutionCapacityExceeded, Operation},
            std::pair{&CliErrors::HostFailure, Invariant},
        };
        NativeCliErrorCatalog catalog{.modules = {{.id = {"horo.cli"}, .version = {1, 0, 0}, .errorDomains = {CliErrors::ErrorDomain()}}}};
        catalog.mappings.reserve(standardErrors.size());
        for (const auto &[descriptor, category] : standardErrors)
            catalog.mappings.emplace_back(descriptor->domain, descriptor->code, category);
        return catalog;
    }

    /** @copydoc NativeCliInvocationDescriptor */
    Cli::CliCommandDescriptor NativeCliInvocationDescriptor() {
        using enum Cli::CliOutputFormat;
        return {.path = {{"cli", "invocation"}},
                .summary = "CLI invocation admission.",
                .output = {.id = "horo.cli.invocation", .version = 1, .formats = Human | Json | JsonLines}};
    }

    /** @copydoc RequestedNativeCliOutputMode */
    Cli::CliProgressOutputMode RequestedNativeCliOutputMode(std::span<const std::string_view> arguments) noexcept {
        using enum Cli::CliProgressOutputMode;
        auto mode = Human;
        while (!arguments.empty()) {
            const auto token = arguments.front();
            arguments = arguments.subspan(1);
            if (token == "--")
                break;
            std::string_view value;
            if ((token == "--output" || token == "-o") && !arguments.empty()) {
                value = arguments.front();
                arguments = arguments.subspan(1);
            } else if (token.starts_with("--output=")) {
                value = token.substr(9);
            } else {
                continue;
            }
            if (value == "json")
                mode = Json;
            else if (value == "jsonl")
                mode = JsonLines;
            else if (value == "human")
                mode = Human;
        }
        return mode;
    }

    /** @copydoc ParseNativeCliRequest */
    Result<Cli::CliCommandRequest> ParseNativeCliRequest(const std::span<const std::string_view> arguments,
                                                         const Result<Cli::CliCommandRegistry> &registry,
                                                         const Cli::CliParserContext &context, std::optional<Error> admissionFailure) {
        if (admissionFailure)
            return Result<Cli::CliCommandRequest>::Failure(std::move(*admissionFailure));
        if (registry.HasError())
            return Result<Cli::CliCommandRequest>::Failure(registry.ErrorValue());
        return Cli::CliOptionParser::Parse(arguments, registry.Value(), context);
    }
}  // namespace Horo::Application::Internal
