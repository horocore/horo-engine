#include "CliHost.h"

#include "CliHostCommands.h"
#include "CliHostErrorTranslation.h"
#include "ExtensionScriptCliHost.h"
#include "Horo/Cli/CliErrors.h"
#include "Horo/Cli/CliOutputPresenter.h"
#include "Horo/Extensions/ExtensionErrors.h"
#include "Horo/Extensions/HeadlessExtensionHost.h"
#include "Horo/Foundation/Utf8.h"
#include "Horo/Platform/ExternalProcess.h"
#include "Horo/Runtime/Save/SaveTelemetry.h"
#include "HostModuleComposition.h"
#include "NativeCliAdmission.h"
#include "NativeCliInvocation.h"
#include "NavigationCliHost.h"
#include "PackageCliHost.h"
#include "PlatformServicesCliHost.h"
#include "PrefabCliHost.h"
#include "SaveCliHost.h"
#include "WorkspaceLiveCli.h"

#include <iterator>
#include <new>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace Horo::Application::Internal {
    namespace {
        using namespace Cli;

        /** @brief Closed legacy compatibility normalization at the host boundary. */
        std::vector<std::string_view> NormalizeArguments(const std::span<const std::string_view> arguments) {
            std::vector<std::string_view> normalized;
            if (arguments.empty())
                return {"host", "inspect"};
            if (arguments.front() == "--help" || arguments.front() == "-h")
                normalized = {"host", "help"};
            else if (arguments.front() == "--emit-observability-smoke")
                normalized = {"observability", "smoke"};
            else if (arguments.front() == "--diagnostic-bundle")
                normalized = {"diagnostics", "bundle", "--output-path"};
            else
                return {arguments.begin(), arguments.end()};
            normalized.insert(normalized.end(), arguments.begin() + 1, arguments.end());
            return normalized;
        }

        /** @brief Pure filesystem spelling adapter; validation does not perform I/O or select a root. */
        class NativePathNormalizer final : public ICliPathNormalizer {
        public:
            Result<std::string> Normalize(const std::string_view text) const override {
                if (text.empty() || text.find('\0') != std::string_view::npos || !IsValidUtf8ScalarSequence(text))
                    return Result<std::string>::Failure(MakeError(CliErrors::ParseFailed));
                const auto spelling = std::filesystem::path{std::u8string{text.begin(), text.end()}}.lexically_normal().generic_u8string();
                return Result<std::string>::Success(std::string{spelling.begin(), spelling.end()});
            }
        };

        /** @brief Conservative toolchain authority unchanged from the existing headless host. */
        class DenyToolchainPolicy final : public Extensions::IToolchainInvocationPolicy {
        public:
            Result<ExternalProcessRequest> Resolve(const Extensions::ToolchainProviderDescriptor &,
                                                   const Extensions::ToolchainInvocationIntent &) const override {
                return Result<ExternalProcessRequest>::Failure(MakeError(Extensions::ExtensionErrors::ToolchainPolicyRejected));
            }
        };

        /** @brief Reverse shutdown on every terminal path; borrowed adapters are destroyed first. */
        struct HostSession final {
            std::unique_ptr<ModuleHost> modules;
            std::shared_ptr<HostObservabilitySession> observability;
            std::unique_ptr<Runtime::SaveTelemetryRegistration> saveTelemetry;
            std::unique_ptr<Extensions::HeadlessExtensionHost> extensions;
            ExtensionScriptCliHost *script{};

            ~HostSession() {
                if (extensions) {
                    extensions->Shutdown();
                    if (script) {
                        try {
                            script->ObserveShutdown(extensions->Inspect());
                        } catch (...) { /* Unknown cleanup proof retains this invocation's owned staging. */
                        }
                    }
                }
                saveTelemetry.reset();
                if (modules)
                    modules->DeactivateAll();
            }
        };

        /** @brief Starts the existing application session with explicit process-owned dependencies. */
        Result<void> ActivateSession(HostSession &session, HostObservabilityIdentity identity, const DenyToolchainPolicy &toolchain,
                                     NativeExternalProcessRunner &processes, ExtensionScriptCliHost &script,
                                     const CliCommandRequest &request, const CancellationToken &cancellation) {
            auto composed = ComposeHostModules({.host = HostKind::Headless});
            if (composed.HasError())
                return Result<void>::Failure(composed.ErrorValue());
            session.modules = std::move(composed).Value();
            session.observability =
                HostObservabilitySession::Start({.logging = {.logDirectory = "~/.horo/logs",
                                                             .baseName = "horo-engine",
                                                             .hostName = "horo-engine",
                                                             .hostVersion = identity.engineVersion,
                                                             .captureProcessFaults = true},
                                                 .identity = std::move(identity),
                                                 .summaries = {&Runtime::SummarizeSaveTelemetry},
                                                 .summaryOnlyNamespaces = {std::string{Runtime::SaveTelemetryDiagnosticNamespace},
                                                                           std::string{Runtime::SaveDiagnosticErrorDomain},
                                                                           std::string{Runtime::SaveDiagnosticCodeNamespace}}});
            if (!session.observability)
                return Result<void>::Failure(MakeError(CliErrors::HostFailure));
            auto saveTelemetry = Runtime::SaveTelemetryRegistration::Create();
            if (saveTelemetry.HasError())
                return Result<void>::Failure(saveTelemetry.ErrorValue());
            session.saveTelemetry = std::move(saveTelemetry).Value();
            session.script = &script;
            auto configuration = script.Prepare(request, cancellation);
            if (configuration.HasError())
                return Result<void>::Failure(configuration.ErrorValue());
            auto extensions = Extensions::HeadlessExtensionHost::Create(std::move(configuration).Value(), toolchain, processes);
            if (extensions.HasError())
                return Result<void>::Failure(extensions.ErrorValue());
            session.extensions = std::move(extensions).Value();
            if (auto configured = script.ConfigureModuleOperations(*session.extensions); configured.HasError())
                return configured;
            script.BeginActivation();
            auto started = session.extensions->Start(script.Locations());
            if (started.HasValue())
                script.ActivationSucceeded();
            return started;
        }

        /** @brief Binds one invocation's explicit package and navigation owners to the admitted adapters. */
        std::vector<CliCommandAdapterRegistration> CommandAdapters(std::span<const CliCommandDescriptor> descriptors,
                                                                   const std::shared_ptr<HostObservabilitySession> &observability,
                                                                   PackageCliHost &packages, NavigationCliHost &navigation) {
            auto adapters = HostCommandAdapters(descriptors, observability, {}, &packages, &navigation);
            auto packageAdapters =
                Cli::MakePackageCommandAdapters([&packages](const CliCommandRequest &command, const CliExecutionContext &context) {
                return packages.Bind(command, context);
            }, [&packages] {
                return packages.Boundary();
            });
            adapters.insert(adapters.end(), std::make_move_iterator(packageAdapters.begin()),
                            std::make_move_iterator(packageAdapters.end()));
            adapters.push_back(MakePackageUpdatePreviewCommandAdapter());
            adapters.push_back(MakePackageApplyUpdateCommandAdapter());
            adapters.push_back(MakePackageRollbackPreviewCommandAdapter());
            adapters.push_back(MakePackageRollbackUpdateCommandAdapter());
            adapters.push_back(MakePackageRemovalPreviewCommandAdapter());
            adapters.push_back(MakePackageApplyRemovalCommandAdapter());
            adapters.push_back(
                Cli::MakeNavigationBakeCommandAdapter([&navigation](const CliCommandRequest &command, const CliExecutionContext &context) {
                return navigation.Bind(command, context);
            }));
            adapters.push_back(
                MakePlatformServicesValidationCommandAdapter({.profile = PlatformServices::PlatformServicesHostProfile::HeadlessServer}));
            adapters.push_back(MakePlatformServicesCookCommandAdapter({.profile = PlatformServices::PlatformServicesHostProfile::Cook},
                                                                      std::make_shared<NativeDurableFileSystem>()));
            adapters.push_back(MakePrefabCookCommandAdapter());
            adapters.push_back(MakePrefabMigrationPlanCommandAdapter());
            for (auto &adapter : MakeSaveCommandAdapters())
                adapters.push_back(std::move(adapter));
            return adapters;
        }

        /** @brief Explicit product command grants shared by descriptor and executable admission; package trust stays separate. */
        std::vector<CliCapabilityId> CommandCapabilities() {
            return {{"horo.extension.module-run"},
                    {"horo.extension.script-run"},
                    {"horo.mcp.serve"},
                    {"horo.observability.smoke"},
                    {"horo.package.manage"},
                    {"horo.navigation.bake"},
                    {"horo.platform-services.validate"},
                    {"horo.platform-services.cook"},
                    {"horo.prefab.cook"},
                    {"horo.prefab.migration-plan"},
                    {"horo.save.inspect"}};
        }

        /** @brief Admits mutation authority before application startup and preserves the same policy for dispatch. */
        Result<CliDispatchPolicy> AdmitDispatchPolicy(const CliCommandDescriptor &descriptor) {
            CliDispatchPolicy policy{.activeHost = CliHostKind::HoroEngine,
                                     .maximumSideEffects = CliSideEffectPolicy::WritesFiles,
                                     .grantedCapabilities = CommandCapabilities()};
            if (static_cast<unsigned>(descriptor.sideEffects) > static_cast<unsigned>(policy.maximumSideEffects))
                return Result<CliDispatchPolicy>::Failure(MakeError(CliErrors::SideEffectUnauthorized));
            return Result<CliDispatchPolicy>::Success(std::move(policy));
        }

        /** @brief Owns a mutable admitted dispatcher before invoking its borrowed application services. */
        int ExecuteCommand(CliCommandRegistry registry, const CliCommandRequest &request, HostObservabilityIdentity identity,
                           CliOutputPresenter &presenter, const bool terminal) {
            const auto *descriptor = registry.Find(request.command);
            if (descriptor == nullptr)
                return CompleteNativeCliError(presenter, MakeError(CliErrors::ExecutionContextInvalid));
            auto dispatchPolicy = AdmitDispatchPolicy(*descriptor);
            if (dispatchPolicy.HasError())
                return CompleteNativeCliError(presenter, dispatchPolicy.ErrorValue());
            const bool protocol = request.command.segments == std::vector<std::string>{"mcp", "serve"};
            NativeCliInvocation invocation{request, *descriptor, protocol, terminal};
            if (const auto started = invocation.Start(); started.HasError())
                return CompleteNativeCliError(presenter, started.ErrorValue());
            DenyToolchainPolicy toolchain;
            NativeExternalProcessRunner processes;
            ExtensionScriptCliHost script;
            HostSession session;
            PackageCliHost packages;
            NavigationCliHost navigation;
            if (const auto activated =
                    ActivateSession(session, std::move(identity), toolchain, processes, script, request, invocation.Token());
                activated.HasError()) {
                if (invocation.TimedOut())
                    return CompleteNativeCliError(presenter, WrapError(CliErrors::ExecutionTimedOut, activated.ErrorValue(),
                                                                       "CLI startup exceeded its invocation deadline."));
                return CompleteNativeCliError(presenter, activated.ErrorValue());
            }
            auto adapters = CommandAdapters(registry.Commands(), session.observability, packages, navigation);
            adapters.push_back(MakeExtensionScriptCommandAdapter(script, *session.extensions));
            adapters.push_back(MakeModuleScriptCommandAdapter(script, *session.extensions));
            return invocation.Dispatch(std::move(registry), std::move(adapters), std::move(dispatchPolicy).Value(), request, presenter);
        }
    }  // namespace

    /** @copydoc RunCli */
    int RunCli(const std::span<const std::string_view> arguments, HostObservabilityIdentity identity, std::ostream &output,
               std::ostream &diagnostics, const bool terminal, std::optional<Error> admissionFailure) {
        if (IsWorkspaceLiveInvocation(arguments))
            return RunWorkspaceLiveCli(arguments, output, diagnostics, terminal, std::move(admissionFailure));
        const auto descriptors = DescribeHostCommands();
        auto translator = MakeCliHostErrorTranslator();
        if (!translator)
            return 1;
        const auto normalized = NormalizeArguments(arguments);
        NativePathNormalizer paths;
        auto registry = CliCommandRegistry::Create(descriptors, {.activeHost = CliHostKind::HoroEngine,
                                                                 .supportedContractVersion = {1, 0, 0},
                                                                 .grantedCapabilities = CommandCapabilities()});
        const auto parsed = ParseNativeCliRequest(normalized, registry, {.pathNormalizer = &paths, .terminalAvailable = terminal},
                                                  std::move(admissionFailure));
        const auto *selected = parsed.HasValue() ? registry.Value().Find(parsed.Value().command) : nullptr;
        const bool protocol = normalized.size() >= 2 && normalized[0] == "mcp" && normalized[1] == "serve";
        // Even syntax/startup failures use stderr once stdio protocol ownership is requested.
        CliOutputPresenter presenter(selected ? *selected : NativeCliInvocationDescriptor(), {1}, std::move(*translator),
                                     protocol ? diagnostics : output, diagnostics, RequestedNativeCliOutputMode(arguments), terminal);
        if (parsed.HasError())
            return presenter.Complete(CliTerminalResult::Failure({.invocation = {1}}, parsed.ErrorValue())).exitCode;
        if (parsed.Value().command.segments == std::vector<std::string>{"host", "help"})
            return presenter
                .Complete(
                    CliTerminalResult::Success({.invocation = {1}}, {.fields = {{"help", registry.Value().GenerateHelp("horo-engine")}}}))
                .exitCode;
        // Closed adapters return domain failures as Results. Native lifecycle/path operations and container
        // construction can still fail through these standard exception contracts at the process boundary.
        try {
            return ExecuteCommand(std::move(registry).Value(), parsed.Value(), std::move(identity), presenter, terminal);
        } catch (const std::system_error &) {
            return presenter.HostFailure().exitCode;
        } catch (const std::length_error &) {
            return presenter.HostFailure().exitCode;
        } catch (const std::bad_alloc &) {
            return presenter.HostFailure().exitCode;
        }
    }
}  // namespace Horo::Application::Internal
