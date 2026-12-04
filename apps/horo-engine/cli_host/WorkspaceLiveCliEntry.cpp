#include "Horo/Cli/CliErrors.h"
#include "Horo/Cli/CliOutputPresenter.h"
#include "NativeCliAdmission.h"
#include "NativeCliInvocation.h"
#include "WorkspaceLiveCli.h"
#include "WorkspaceLivePipe.h"

#include <array>
#include <new>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace Horo::Application::Internal {
    namespace {
        using namespace Cli;

        /** @brief Extends terminal error policy with the local client transport errors. */
        std::optional<Hosts::ErrorTranslator> MakeWorkspaceLiveErrorTranslator() {
            using enum Hosts::ExitCategory;
            const std::array errors{std::pair{&WorkspaceLiveErrors::Unavailable, Operation},
                                    std::pair{&WorkspaceLiveErrors::InvalidMessage, Usage},
                                    std::pair{&WorkspaceLiveErrors::Rejected, Operation}};
            auto [modules, mappings] = DescribeNativeCliErrors();
            ModuleErrorDomainDescriptor transport{.id = WorkspaceLiveErrors::Unavailable.domain};
            for (const auto &[descriptor, category] : errors) {
                transport.descriptors.push_back(descriptor);
                mappings.emplace_back(descriptor->domain, descriptor->code, category);
            }
            modules.push_back({.id = {"horo.host.cli"}, .version = {1, 0, 0}, .errorDomains = {std::move(transport)}});
            auto registry = BuildErrorCodeRegistry(modules);
            if (registry.HasError())
                return std::nullopt;
            return Hosts::ErrorTranslator::Create(std::move(registry).Value(), mappings);
        }

        /** @brief Dispatches one admitted workspace command with local mutation authority. */
        int ExecuteWorkspaceCommand(CliCommandRegistry &&registry, const CliCommandDescriptor &descriptor, const CliCommandRequest &request,
                                    CliOutputPresenter &presenter, const bool terminal) {
            auto adapter = BindWorkspaceLiveCommand(descriptor);
            if (!adapter)
                return CompleteNativeCliError(presenter, MakeError(CliErrors::ExecutionContextInvalid));
            NativeCliInvocation invocation{request, descriptor, false, terminal};
            if (const auto started = invocation.Start(); started.HasError())
                return CompleteNativeCliError(presenter, started.ErrorValue());
            std::vector<CliCommandAdapterRegistration> adapters;
            adapters.push_back(std::move(*adapter));
            return invocation.Dispatch(std::move(registry), std::move(adapters),
                                       {.activeHost = CliHostKind::HoroEngine, .maximumSideEffects = CliSideEffectPolicy::MutatesState},
                                       request, presenter);
        }
    }  // namespace

    /** @copydoc RunWorkspaceLiveCli */
    int RunWorkspaceLiveCli(const std::span<const std::string_view> arguments, std::ostream &output, std::ostream &diagnostics,
                            const bool terminal, std::optional<Error> admissionFailure) {
        auto translator = MakeWorkspaceLiveErrorTranslator();
        if (!translator)
            return 1;
        auto registry = CliCommandRegistry::Create(DescribeWorkspaceLiveCommands(),
                                                   {.activeHost = CliHostKind::HoroEngine, .supportedContractVersion = {1, 0, 0}});
        const auto parsed = ParseNativeCliRequest(arguments, registry, {.terminalAvailable = terminal}, std::move(admissionFailure));
        const auto *selected = parsed.HasValue() ? registry.Value().Find(parsed.Value().command) : nullptr;
        CliOutputPresenter presenter{selected ? *selected : NativeCliInvocationDescriptor(),
                                     {1},
                                     std::move(*translator),
                                     output,
                                     diagnostics,
                                     RequestedNativeCliOutputMode(arguments),
                                     terminal};
        if (parsed.HasError())
            return presenter.Complete(CliTerminalResult::Failure({.invocation = {1}}, parsed.ErrorValue())).exitCode;
        if (!selected)
            return CompleteNativeCliError(presenter, MakeError(CliErrors::ExecutionContextInvalid));
        try {
            return ExecuteWorkspaceCommand(std::move(registry).Value(), *selected, parsed.Value(), presenter, terminal);
        } catch (const std::system_error &) {
            return presenter.HostFailure().exitCode;
        } catch (const std::length_error &) {
            return presenter.HostFailure().exitCode;
        } catch (const std::bad_alloc &) {
            return presenter.HostFailure().exitCode;
        }
    }
}  // namespace Horo::Application::Internal
