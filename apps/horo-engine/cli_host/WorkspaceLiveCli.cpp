#include "WorkspaceLiveCli.h"

#include "Horo/Cli/CliErrors.h"
#include "WorkspaceLiveClientProtocol.h"
#include "WorkspaceLivePipe.h"

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <thread>
#include <utility>

namespace Horo::Application::Internal {
    namespace {
        using Output = Result<Cli::CliCommandResult>;

        struct WorkspaceCommand final {
            std::string_view name;
            std::string_view schema;
            std::string_view summary;
            bool propose;
        };

        constexpr std::array Commands{
            WorkspaceCommand{"scene", "horo.cli.workspace-scene",
                             "Read the open Editor's current authored scene, including unsaved state.", false},
            WorkspaceCommand{"propose", "horo.cli.workspace-proposal",
                             "Send a scene proposal to an open Editor for review.", true},
        };
        constexpr std::string_view CommandFamily{"workspace"};

        /** @brief Builds one inert route from its declaration. */
        Cli::CliCommandDescriptor Describe(const WorkspaceCommand &command) {
            using namespace Cli;
            CliCommandDescriptor descriptor;
            descriptor.path.segments = {std::string{CommandFamily}, std::string{command.name}};
            descriptor.summary = command.summary;
            descriptor.output = {.id = std::string{command.schema},
                                 .version = 1,
                                 .formats = CliOutputFormat::Human | CliOutputFormat::Json | CliOutputFormat::JsonLines};
            descriptor.hosts = CliHostAvailability::HoroEngine;
            descriptor.contractVersion = {1, 0, 0};
            descriptor.ownerId = "horo.host.cli";
            descriptor.cancellation = CliCancellationPolicy::Cooperative;
            descriptor.timeout = {.defaultMilliseconds = 120'000, .maximumMilliseconds = 120'000};
            descriptor.interactive = CliInteractivePolicy::Forbidden;
            descriptor.sideEffects = command.propose ? CliSideEffectPolicy::MutatesState : CliSideEffectPolicy::ReadsState;
            descriptor.options.push_back({.name = "session",
                                          .summary = "Session ID displayed by the Editor MCP Commands panel.",
                                          .valueKind = CliOptionValueKind::String,
                                          .required = true});
            descriptor.options.push_back({.name = "arguments",
                                          .summary = "JSON arguments for the Scene query or proposal.",
                                          .valueKind = CliOptionValueKind::String,
                                          .required = command.propose});
            return descriptor;
        }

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
                    auto response = DecodeWorkspaceLiveReply(*message);
                    if (!response)
                        return Output::Failure(MakeError(WorkspaceLiveErrors::Rejected));
                    return Output::Success({.fields = {{"result", std::move(*response)}}});
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return Output::Failure(MakeError(Cli::CliErrors::ExecutionCancelled));
        }
        /** @brief Adapts a single admitted terminal invocation to the local workspace transport. */
        class WorkspaceLiveAdapter final : public Cli::ICliCommandAdapter {
        public:
            WorkspaceLiveAdapter(Cli::CliCommandDescriptor descriptor, const bool propose)
                : descriptor_(std::move(descriptor)), propose_(propose) {}

            const Cli::CliCommandDescriptor &GetDescriptor() const noexcept override {
                return descriptor_;
            }

            Output Execute(const Cli::CliCommandRequest &request, Cli::CliExecutionContext &context) override {
                if (context.IsStopRequested())
                    return Output::Failure(MakeError(Cli::CliErrors::ExecutionCancelled));
                const auto *session = InvocationOption(request, "session");
                const auto *arguments = InvocationOption(request, "arguments");
                if (!session)
                    return Output::Failure(MakeError(Cli::CliErrors::ParseFailed));
                const auto message =
                    EncodeWorkspaceLiveRequest(propose_, arguments ? std::optional<std::string_view>{*arguments} : std::nullopt);
                if (!message)
                    return Output::Failure(MakeError(Cli::CliErrors::ParseFailed));
                auto connection = WorkspaceLivePipe::Connect(*session);
                if (connection.HasError())
                    return Output::Failure(connection.ErrorValue());
                auto pipe = std::move(connection).Value();
                if (const auto sent = pipe.Send(*message); sent.HasError())
                    return Output::Failure(sent.ErrorValue());
                return WaitForReply(pipe, context);
            }

        private:
            Cli::CliCommandDescriptor descriptor_;
            bool propose_;
        };
    }  // namespace

    /** @copydoc DescribeWorkspaceLiveCommands */
    std::array<Cli::CliCommandDescriptor, 2> DescribeWorkspaceLiveCommands() {
        return {Describe(Commands[0]), Describe(Commands[1])};
    }

    /** @copydoc IsWorkspaceLiveInvocation */
    bool IsWorkspaceLiveInvocation(const std::span<const std::string_view> arguments) noexcept {
        return !arguments.empty() && arguments.front() == CommandFamily;
    }

    /** @copydoc BindWorkspaceLiveCommand */
    std::optional<Cli::CliCommandAdapterRegistration> BindWorkspaceLiveCommand(const Cli::CliCommandDescriptor &descriptor) {
        const auto &segments = descriptor.path.segments;
        if (segments.size() != 2 || segments.front() != CommandFamily)
            return std::nullopt;
        const auto command = std::ranges::find(Commands, std::string_view{segments.back()}, &WorkspaceCommand::name);
        if (command == Commands.end())
            return std::nullopt;
        return Cli::CliCommandAdapterRegistration{.adapter = std::make_unique<WorkspaceLiveAdapter>(descriptor, command->propose),
                                                   .capabilities = descriptor.requiredCapabilities};
    }
}  // namespace Horo::Application::Internal
