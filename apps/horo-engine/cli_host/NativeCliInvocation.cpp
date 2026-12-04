#include "NativeCliInvocation.h"

#include "CliHostProgressPump.h"
#include "Horo/Cli/CliErrors.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <utility>

namespace Horo::Application::Internal {
    namespace {
        /** @brief Reads the typed timeout supplied by the parser. */
        std::uint64_t InvocationTimeout(const Cli::CliCommandRequest &request, const Cli::CliCommandDescriptor &descriptor) {
            const auto found = std::ranges::find(request.options, "timeout-ms", &Cli::CliParsedOption::name);
            return found == request.options.end() ? descriptor.timeout.defaultMilliseconds
                                                  : static_cast<std::uint64_t>(std::get<std::int64_t>(found->values.front().value));
        }

        /** @brief Produces the immutable native invocation configuration. */
        Result<ConfigurationSnapshot> Configuration() {
            ConfigurationSchema schema;
            if (const auto sealed = schema.Seal(); sealed.HasError())
                return Result<ConfigurationSnapshot>::Failure(sealed.ErrorValue());
            return ConfigurationResolver::Resolve(schema, {}, 1);
        }
    }  // namespace

    /** @copydoc CompleteNativeCliError */
    int CompleteNativeCliError(Cli::CliOutputPresenter &presenter, const Error &error) {
        if (error.domain.Value() == Cli::CliErrors::HostFailure.domain.Value() &&
            error.code.Value() == Cli::CliErrors::HostFailure.code.Value())
            return presenter.HostFailure().exitCode;
        return presenter.Complete(Cli::CliTerminalResult::Failure({.invocation = {1}}, error)).exitCode;
    }

    /** @copydoc NativeCliInvocation::NativeCliInvocation */
    NativeCliInvocation::NativeCliInvocation(const Cli::CliCommandRequest &request, const Cli::CliCommandDescriptor &descriptor,
                                             const bool protocol, const bool terminal)
        : timeout_(InvocationTimeout(request, descriptor)), stop_(std::chrono::milliseconds{timeout_}),
          protocol_(protocol), terminal_(terminal) {}

    /** @copydoc NativeCliInvocation::Start */
    Result<void> NativeCliInvocation::Start() {
        return protocol_ ? Result<void>::Success() : interrupts_.Start(stop_);
    }

    /** @copydoc NativeCliInvocation::Token */
    CancellationToken NativeCliInvocation::Token() const noexcept {
        return stop_.Token();
    }

    /** @copydoc NativeCliInvocation::TimedOut */
    bool NativeCliInvocation::TimedOut() const noexcept {
        return stop_.Reason() == Cli::CliStopReason::TimedOut;
    }

    /** @copydoc NativeCliInvocation::Dispatch */
    int NativeCliInvocation::Dispatch(Cli::CliCommandRegistry registry, std::vector<Cli::CliCommandAdapterRegistration> adapters,
                                      Cli::CliDispatchPolicy policy, const Cli::CliCommandRequest &request,
                                      Cli::CliOutputPresenter &presenter) {
        const auto configuration = Configuration();
        if (configuration.HasError())
            return CompleteNativeCliError(presenter, configuration.ErrorValue());
        auto admitted = Cli::CliDispatcher::Create(std::move(registry), std::move(adapters), std::move(policy));
        if (admitted.HasError())
            return CompleteNativeCliError(presenter, admitted.ErrorValue());
        auto dispatcher = std::move(admitted).Value();

        Cli::CliProgressMailbox mailbox;
        std::optional<CliHostProgressPump> progress;
        if (!protocol_)
            progress.emplace(mailbox, presenter, stop_, terminal_);
        const auto result = dispatcher.Dispatch(request, {.invocation = {1},
                                                          .configuration = &configuration.Value(),
                                                          .cancellation = stop_.Token(),
                                                          .forceCancellation = stop_.ForceToken(),
                                                          .stopControl = &stop_,
                                                          .progress = protocol_ ? nullptr : &mailbox,
                                                          .timeoutMilliseconds = timeout_});
        if (progress) {
            if (const auto presented = progress->Finish(); presented.HasError())
                return CompleteNativeCliError(presenter, presented.ErrorValue());
        }
        return presenter.Complete(result).exitCode;
    }
}  // namespace Horo::Application::Internal
