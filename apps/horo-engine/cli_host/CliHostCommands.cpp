#include "CliHostCommands.h"

#include "ExtensionScriptCliHost.h"
#include "Horo/Cli/CliErrors.h"
#include "Horo/Cli/NavigationCommands.h"
#include "Horo/Cli/PackageCommands.h"
#include "Horo/Foundation/Telemetry/Telemetry.h"
#include "Horo/Runtime/Save/SaveTelemetry.h"
#include "McpServe.h"
#include "NavigationCliHost.h"
#include "PackageCliHost.h"
#include "PlatformServicesCliHost.h"
#include "PrefabCliHost.h"
#include "WorkspaceLiveCli.h"

#include <algorithm>
#include <memory>
#include <span>
#include <utility>

namespace Horo::Application::Internal {
    namespace {
        /** @brief Uses a portable UTF-8 path spelling on every supported platform. */
        std::string Utf8Path(const std::filesystem::path &path) {
            const auto spelling = path.generic_u8string();
            return {spelling.begin(), spelling.end()};
        }

        /** @brief Formats closed Save category names for the existing scalar CLI result schema. */
        std::string JoinCategoryNames(const std::span<const std::string_view> categories) {
            std::string joined;
            for (const auto category : categories) {
                if (!joined.empty())
                    joined += ", ";
                joined += category;
            }
            return joined;
        }
        /** @brief Existing production operation selected by accepted inert metadata. */
        enum class HostCommand {
            Inspect,
            Smoke,
            Bundle,
            Help,
            McpServe,
            WorkspaceScene,
            WorkspacePropose,
            Unknown
        };

        /** @brief Selects the command without exposing business dispatch to protocol output. */
        HostCommand SelectCommand(const Cli::CommandPath &path) {
            using enum HostCommand;
            if (path.segments == std::vector<std::string>{"mcp", "serve"})
                return McpServe;
            if (path.segments == std::vector<std::string>{"workspace", "scene"})
                return WorkspaceScene;
            if (path.segments == std::vector<std::string>{"workspace", "propose"})
                return WorkspacePropose;
            if (path.segments == std::vector<std::string>{"observability", "smoke"})
                return Smoke;
            if (path.segments == std::vector<std::string>{"diagnostics", "bundle"})
                return Bundle;
            if (path.segments == std::vector<std::string>{"host", "help"})
                return Help;
            if (path.segments == std::vector<std::string>{"host", "inspect"})
                return Inspect;
            return Unknown;
        }

        /** @brief Names the distinct versioned result shape owned by each production command. */
        std::string OutputSchemaId(const HostCommand command) {
            using enum HostCommand;
            switch (command) {
                case Inspect:
                    return "horo.cli.host-inspection";
                case Smoke:
                    return "horo.cli.observability-smoke";
                case Bundle:
                    return "horo.cli.diagnostic-bundle";
                case Help:
                    return "horo.cli.help";
                case McpServe:
                    return "horo.cli.mcp-service";
                case WorkspaceScene:
                    return "horo.cli.workspace-scene";
                case WorkspacePropose:
                    return "horo.cli.workspace-proposal";
                case Unknown:
                    return "horo.cli.invocation";
            }
            return "horo.cli.invocation";
        }

        /** @brief Adapter over shared host observability operations; never writes protocol streams. */
        class HostCommandAdapter final : public Cli::ICliCommandAdapter {
        public:
            HostCommandAdapter(Cli::CliCommandDescriptor descriptor, std::shared_ptr<HostObservabilitySession> session, std::string help,
                               PackageCliHost *packages, NavigationCliHost *navigation)
                : packages_(packages), navigation_(navigation), descriptor_(std::move(descriptor)), session_(std::move(session)),
                  help_(std::move(help)), command_(SelectCommand(descriptor_.path)) {}

            const Cli::CliCommandDescriptor &GetDescriptor() const noexcept override {
                return descriptor_;
            }

            Result<Cli::CliCommandResult> Execute(const Cli::CliCommandRequest &request, Cli::CliExecutionContext &context) override {
                if (context.IsStopRequested())
                    return Result<Cli::CliCommandResult>::Failure(MakeError(Cli::CliErrors::ExecutionCancelled));
                using enum HostCommand;
                switch (command_) {
                    case Help:
                        return Result<Cli::CliCommandResult>::Success({.fields = {{"help", help_}}});
                    case Inspect:
                        return Result<Cli::CliCommandResult>::Success({.fields = {{"initialized", true}}});
                    case Smoke:
                        return SmokeResult();
                    case Bundle:
                        return BundleResult(request, context);
                    case McpServe:
                        return Serve(request, context);
                    case WorkspaceScene:
                    case WorkspacePropose:
                        return RunWorkspaceLiveCommand(request, context, command_ == WorkspacePropose);

                    case Unknown:
                        return Result<Cli::CliCommandResult>::Failure(MakeError(Cli::CliErrors::CommandUnavailable));
                }
                return Result<Cli::CliCommandResult>::Failure(MakeError(Cli::CliErrors::ExecutionContextInvalid));
            }

        private:
            /** @brief Tests a canonical parser-owned option without reparsing protocol input. */
            static bool HasOption(const Cli::CliCommandRequest &request, std::string_view name) {
                return std::ranges::any_of(request.options, [name](const Cli::CliParsedOption &option) {
                    return option.name == name;
                });
            }

            /** @brief Binds only explicitly selected project services before handing exclusive stdio to MCP. */
            Result<Cli::CliCommandResult> Serve(const Cli::CliCommandRequest &request, const Cli::CliExecutionContext &context) {
                McpPackageBinding packages;
                if (HasOption(request, "package-cache-root") || HasOption(request, "package-temporary-root")) {
                    if (!packages_)
                        return Result<Cli::CliCommandResult>::Failure(MakeError(Cli::CliErrors::CommandUnavailable));
                    auto acquired = packages_->BindMcp(request, context);
                    if (acquired.HasError())
                        return Result<Cli::CliCommandResult>::Failure(acquired.ErrorValue());
                    packages = std::move(acquired).Value();
                }
                McpNavigationBinding navigation;
                if (HasOption(request, "definition")) {
                    if (!navigation_)
                        return Result<Cli::CliCommandResult>::Failure(MakeError(Cli::CliErrors::CommandUnavailable));
                    auto acquired = navigation_->BindMcp(request, context);
                    if (acquired.HasError())
                        return Result<Cli::CliCommandResult>::Failure(acquired.ErrorValue());
                    navigation = std::move(acquired).Value();
                }
                if (const auto served = ServeNativeMcp(context, session_, std::move(packages), std::move(navigation)); served.HasError())
                    return Result<Cli::CliCommandResult>::Failure(served.ErrorValue());
                return Result<Cli::CliCommandResult>::Success({});
            }

            /** @brief Calls the existing observability smoke operation without changing its metrics. */
            Result<Cli::CliCommandResult> SmokeResult() const {
                if (const auto emitted = EmitHostObservabilitySmoke(); emitted.HasError())
                    return Result<Cli::CliCommandResult>::Failure(emitted.ErrorValue());
                return Result<Cli::CliCommandResult>::Success({.fields = {{"completed", true}}});
            }

            /** @brief Calls the same diagnostic bundle service used by other application hosts. */
            Result<Cli::CliCommandResult> BundleResult(const Cli::CliCommandRequest &request, Cli::CliExecutionContext &context) const {
                const auto option = std::ranges::find(request.options, "output-path", &Cli::CliParsedOption::name);
                if (option == request.options.end() || option->values.size() != 1 ||
                    option->values.front().source != Cli::CliValueSource::Invocation)
                    return Result<Cli::CliCommandResult>::Failure(MakeError(Cli::CliErrors::ParseFailed));
                const auto *path = std::get_if<Cli::CliPathValue>(&option->values.front().value);
                if (path == nullptr)
                    return Result<Cli::CliCommandResult>::Failure(MakeError(Cli::CliErrors::ParseFailed));
                const auto outputPath = std::filesystem::path{std::u8string{path->value.begin(), path->value.end()}};
                if (const auto destination = Diagnostics::ValidateDiagnosticBundleDestination(outputPath); destination.HasError())
                    return Result<Cli::CliCommandResult>::Failure(destination.ErrorValue());
                if (const auto progress =
                        context.ReportProgress({.phase = "bundle", .completion = 0.0F, .message = "Collecting diagnostics"});
                    progress.HasError())
                    return Result<Cli::CliCommandResult>::Failure(progress.ErrorValue());
                const auto result = session_->GenerateDiagnosticBundle({.outputPath = outputPath});
                if (result.HasError())
                    return Result<Cli::CliCommandResult>::Failure(result.ErrorValue());
                return Result<Cli::CliCommandResult>::Success(
                    {.fields = {{"outputPath", Utf8Path(result.Value().outputPath)},
                                {"fileCount", static_cast<std::int64_t>(result.Value().fileCount)},
                                {"missingOptionalCount", static_cast<std::int64_t>(result.Value().missingOptionalCount)},
                                {"saveIncludedCategories", JoinCategoryNames(Runtime::SaveBundleIncludedCategories)},
                                {"saveExcludedCategories", JoinCategoryNames(Runtime::SaveBundleExcludedCategories)}}});
            }

            PackageCliHost *packages_{};
            NavigationCliHost *navigation_{};
            Cli::CliCommandDescriptor descriptor_;
            std::shared_ptr<HostObservabilitySession> session_;
            std::string help_;
            HostCommand command_;
        };

        /** @brief Declares exclusive stdio and optional host-owned project bindings as inert command metadata. */
        void ConfigureMcpDescriptor(Cli::CliCommandDescriptor &descriptor) {
            descriptor.summary = "Serve the MCP-owned local protocol on exclusive stdio.";
            descriptor.requiredCapabilities = {{"horo.mcp.serve"},
                                               {"horo.navigation.bake"},
                                               {"horo.observability.smoke"},
                                               {"horo.package.manage"}};
            descriptor.options.push_back({.name = "definition",
                                          .summary = "Optional exact navigation definition UUID for project-bound bake tools.",
                                          .valueKind = Cli::CliOptionValueKind::String});
            for (const char *storageOption : {"package-cache-root", "package-temporary-root"})
                descriptor.options.push_back({.name = storageOption,
                                              .summary = "Optional explicit project package host storage root.",
                                              .valueKind = Cli::CliOptionValueKind::Path});
            descriptor.sideEffects = Cli::CliSideEffectPolicy::WritesFiles;
            descriptor.stdinPolicy = Cli::CliStdinPolicy::BinaryStream;
        }

        /** @brief Describes one explicit live Workspace action without resolving a project path. */
        void ConfigureWorkspaceDescriptor(Cli::CliCommandDescriptor &descriptor, const bool propose) {
            descriptor.summary = propose ? "Send a scene proposal to an open Editor for review."
                                         : "Read the open Editor's current authored scene, including unsaved state.";
            descriptor.timeout = {.defaultMilliseconds = 120'000, .maximumMilliseconds = 120'000};
            descriptor.sideEffects = propose ? Cli::CliSideEffectPolicy::MutatesState : Cli::CliSideEffectPolicy::ReadsState;
            descriptor.options.push_back({.name = "session",
                                          .summary = "Session ID displayed by the Editor Workspace Commands panel.",
                                          .valueKind = Cli::CliOptionValueKind::String,
                                          .required = true});
            descriptor.options.push_back({.name = "arguments",
                                          .summary = "JSON arguments for the Scene query or proposal.",
                                          .valueKind = Cli::CliOptionValueKind::String,
                                          .required = propose});
        }
    }  // namespace

    /** @copydoc EmitHostObservabilitySmoke */
    Result<void> EmitHostObservabilitySmoke() {
        const auto counter = Telemetry::Runtime::RegisterCounter(
            {.name = "game.smoke.completed", .subsystem = "Game.Smoke", .unit = Telemetry::MetricUnit::Count});
        const auto gauge = Telemetry::Runtime::RegisterGauge(
            {.name = "plugin.example.active", .subsystem = "Plugin.example", .unit = Telemetry::MetricUnit::Count});
        counter.Add();
        gauge.Set(1.0);
        static_cast<void>(Telemetry::Runtime::EmitEvent("Game.Smoke", "game.smoke.completed", Log::Level::Info,
                                                        "Headless observability smoke completed"));
        return Result<void>::Success();
    }

    /** @copydoc DescribeHostCommands */
    std::vector<Cli::CliCommandDescriptor> DescribeHostCommands() {
        using namespace Cli;
        std::vector<CliCommandDescriptor> descriptors;
        for (const auto &path : std::vector<CommandPath>{{{"host", "inspect"}},
                                                         {{"host", "help"}},
                                                         {{"observability", "smoke"}},
                                                         {{"diagnostics", "bundle"}},
                                                         {{"mcp", "serve"}},
                                                         {{"workspace", "scene"}},
                                                         {{"workspace", "propose"}}}) {
            CliCommandDescriptor descriptor;
            descriptor.path = path;
            descriptor.summary = "Run the declared headless host operation.";
            descriptor.output = {.id = OutputSchemaId(SelectCommand(path)),
                                 .version = 1,
                                 .formats = CliOutputFormat::Human | CliOutputFormat::Json | CliOutputFormat::JsonLines,
                                 .progressRecords = SelectCommand(path) == HostCommand::Bundle};
            descriptor.hosts = CliHostAvailability::HoroEngine;
            descriptor.contractVersion = {1, 0, 0};
            descriptor.ownerId = "horo.host.cli";
            descriptor.cancellation = CliCancellationPolicy::Cooperative;
            descriptor.timeout.maximumMilliseconds = 86'400'000;
            descriptor.interactive = CliInteractivePolicy::Forbidden;
            descriptor.sideEffects = CliSideEffectPolicy::ReadsState;
            if (SelectCommand(path) == HostCommand::Smoke)
                descriptor.requiredCapabilities = {{"horo.observability.smoke"}};
            if (SelectCommand(path) == HostCommand::McpServe) {
                ConfigureMcpDescriptor(descriptor);
            }
            if (SelectCommand(path) == HostCommand::WorkspaceScene || SelectCommand(path) == HostCommand::WorkspacePropose)
                ConfigureWorkspaceDescriptor(descriptor, SelectCommand(path) == HostCommand::WorkspacePropose);
            if (SelectCommand(path) == HostCommand::Bundle) {
                descriptor.sideEffects = CliSideEffectPolicy::WritesFiles;
                descriptor.options.push_back({.name = "output-path",
                                              .summary = "Absolute destination for a new diagnostic ZIP.",
                                              .valueKind = CliOptionValueKind::Path,
                                              .required = true});
            }
            descriptors.push_back(std::move(descriptor));
        }
        descriptors.push_back(DescribeExtensionScriptCommand());
        descriptors.push_back(DescribeModuleScriptCommand());
        auto packages = Cli::DescribePackageCommands();
        descriptors.insert(descriptors.end(), std::make_move_iterator(packages.begin()), std::make_move_iterator(packages.end()));
        descriptors.push_back(DescribePackageUpdatePreviewCommand());
        descriptors.push_back(DescribePackageApplyUpdateCommand());
        descriptors.push_back(DescribePackageRollbackPreviewCommand());
        descriptors.push_back(DescribePackageRollbackUpdateCommand());
        descriptors.push_back(DescribePackageRemovalPreviewCommand());
        descriptors.push_back(DescribePackageApplyRemovalCommand());
        descriptors.push_back(Cli::DescribeNavigationBakeCommand());
        descriptors.push_back(DescribePlatformServicesValidationCommand());
        descriptors.push_back(DescribePlatformServicesCookCommand());
        descriptors.push_back(DescribePrefabCookCommand());
        descriptors.push_back(DescribePrefabMigrationPlanCommand());
        return descriptors;
    }

    /** @copydoc HostCommandAdapters */
    std::vector<Cli::CliCommandAdapterRegistration> HostCommandAdapters(const std::span<const Cli::CliCommandDescriptor> descriptors,
                                                                        std::shared_ptr<HostObservabilitySession> session, std::string help,
                                                                        PackageCliHost *packages, NavigationCliHost *navigation) {
        std::vector<Cli::CliCommandAdapterRegistration> adapters;
        for (const auto &descriptor : descriptors) {
            if (SelectCommand(descriptor.path) == HostCommand::Unknown)
                continue;
            adapters.push_back({.adapter = std::make_unique<HostCommandAdapter>(descriptor, session, help, packages, navigation),
                                .capabilities = descriptor.requiredCapabilities});
        }
        return adapters;
    }
}  // namespace Horo::Application::Internal
