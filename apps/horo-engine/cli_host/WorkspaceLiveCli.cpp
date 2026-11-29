#include "WorkspaceLiveCli.h"

#include "Horo/Cli/CliErrors.h"
#include "WorkspaceLivePipe.h"
#include "WorkspaceLiveProtocol.h"

#include <algorithm>
#include <chrono>
#include <nlohmann/json.hpp>
#include <thread>

namespace Horo::Application::Internal {
    namespace {
        using Json = nlohmann::json;
        using Output = Result<Cli::CliCommandResult>;

        /** @brief Reads only values explicitly selected by this invocation. */
        const std::string *InvocationOption(const Cli::CliCommandRequest &request, const std::string_view name) {
            const auto found = std::ranges::find(request.options, name, &Cli::CliParsedOption::name);
            if (found == request.options.end() || found->values.size() != 1 ||
                found->values.front().source != Cli::CliValueSource::Invocation)
                return nullptr;
            return std::get_if<std::string>(&found->values.front().value);
        }

        /** @brief Waits cooperatively for the live owner's result, including local UI approval. */
        Output WaitForReply(WorkspaceLivePipe &pipe, const Cli::CliExecutionContext &context) {
            while (!context.IsStopRequested()) {
                const auto packet = pipe.Receive();
                if (packet.HasError())
                    return Output::Failure(packet.ErrorValue());
                if (const auto &message = packet.Value()) {
                    const auto response = ParseWorkspaceLivePacket(*message);
                    if (!response.is_object() || !response.contains("result"))
                        return Output::Failure(MakeError(WorkspaceLiveErrors::Rejected));
                    return Output::Success({.fields = {{"result", response.at("result").dump()}}});
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return Output::Failure(MakeError(Cli::CliErrors::ExecutionCancelled));
        }
    }  // namespace

    /** @copydoc RunWorkspaceLiveCommand */
    Result<Cli::CliCommandResult> RunWorkspaceLiveCommand(const Cli::CliCommandRequest &request, const Cli::CliExecutionContext &context,
                                                          const bool propose) {
        const auto *session = InvocationOption(request, "session");
        const auto *arguments = InvocationOption(request, "arguments");
        if (!session || (propose && !arguments) || (arguments && arguments->size() > 8192))
            return Output::Failure(MakeError(Cli::CliErrors::ParseFailed));
        auto input = arguments ? ParseWorkspaceLivePacket(*arguments) : Json::object();
        if (!input.is_object())
            return Output::Failure(MakeError(Cli::CliErrors::ParseFailed));
        auto connection = WorkspaceLivePipe::Connect(*session);
        if (connection.HasError())
            return Output::Failure(connection.ErrorValue());
        const Json message{{"tool", propose ? WorkspaceProposeTool : WorkspaceReadTool}, {"arguments", std::move(input)}};
        auto pipe = std::move(connection).Value();
        if (const auto sent = pipe.Send(message.dump()); sent.HasError())
            return Output::Failure(sent.ErrorValue());
        return WaitForReply(pipe, context);
    }
}  // namespace Horo::Application::Internal
