#pragma once

/** @file NativeCliInvocation.h @brief Shared native terminal invocation lifetime and dispatch. */

#include "CliHostInterrupts.h"
#include "Horo/Cli/CliOutputPresenter.h"

#include <cstdint>
#include <vector>

namespace Horo::Application::Internal {
    /** @brief Presents a terminal error with the typed host-failure disposition when applicable.
     * @param presenter Invocation-owned output presenter.
     * @param error Terminal error with its original diagnostic identity.
     * @return Stable CLI exit code.
     */
    [[nodiscard]] int CompleteNativeCliError(Cli::CliOutputPresenter &presenter, const Error &error);

    /** @brief Owns the deadline, native signal lease and progress writer for one admitted command. */
    class NativeCliInvocation final {
    public:
        /** @brief Captures the same absolute deadline for host preparation and command execution.
         * @param request Parsed options validated against the descriptor.
         * @param descriptor Accepted command and its default timeout.
         * @param protocol Whether stdio owns interrupts and output for a protocol session.
         * @param terminal Whether human output uses terminal cadence.
         */
        NativeCliInvocation(const Cli::CliCommandRequest &request, const Cli::CliCommandDescriptor &descriptor,
                            bool protocol, bool terminal);

        /** @brief Installs native interruption for ordinary CLI calls. @return Success or typed startup failure. */
        [[nodiscard]] Result<void> Start();

        /** @brief Borrows the invocation's cancellation chain for host preparation. @return Cooperative stop token. */
        [[nodiscard]] CancellationToken Token() const noexcept;

        /** @brief Reports whether host preparation reached the invocation deadline. */
        [[nodiscard]] bool TimedOut() const noexcept;

        /** @brief Runs the admitted adapter and joins its progress writer before committing terminal output.
         * @param registry Exact descriptors accepted by the parser.
         * @param adapters Registrations for commands owned by this invocation's composition.
         * @param policy Executable authority for adapter admission and dispatch.
         * @param request Parsed invocation.
         * @param presenter Invocation-owned output presenter.
         * @return Stable CLI exit code.
         */
        [[nodiscard]] int Dispatch(Cli::CliCommandRegistry registry, std::vector<Cli::CliCommandAdapterRegistration> adapters,
                                   Cli::CliDispatchPolicy policy, const Cli::CliCommandRequest &request,
                                   Cli::CliOutputPresenter &presenter);

    private:
        std::uint64_t timeout_;
        Cli::CliInvocationStopController stop_;
        NativeCliInterrupts interrupts_;
        bool protocol_;
        bool terminal_;
    };
}  // namespace Horo::Application::Internal
