#include "Horo/Application/PlayPreviewSession.h"

#include "Horo/Foundation/Utf8.h"
#include "Horo/Platform/ExternalProcessContract.h"
#include "Horo/Platform/PlatformErrors.h"

#include <algorithm>
#include <atomic>
#include <thread>
#include <utility>

namespace Horo::Application {
    namespace {
        using Started = Result<std::unique_ptr<PlayPreviewSession>>;

        /** @brief Only a terminal result or an explicit failure to start proves that no process tree remains.
         * A process I/O failure can also mean the platform could not confirm descendant termination. */
        bool RetirementConfirmed(const Result<ExternalProcessResult> &result) noexcept {
            if (result.HasValue())
                return true;
            const auto &error = result.ErrorValue();
            const auto &refused = PlatformErrors::ProcessLaunchFailed;
            return error.domain.Value() == refused.domain.Value() && error.code.Value() == refused.code.Value();
        }

        /** @brief Keep host-private strings intact, including spaces, without accepting embedded terminators. */
        bool ValidArgument(std::string_view value) {
            return value.size() <= 4096 && value.find('\0') == value.npos && IsValidUtf8ScalarSequence(value);
        }

        /** @brief Accept only bounded, absolute target paths. The injected host owns executable admission. */
        bool ValidCommand(const PlayPreviewCommand &command) {
            if (!ValidArgument(command.executable) || command.arguments.size() > 128 ||
                !std::ranges::all_of(command.arguments, ValidArgument))
                return false;
            const auto &name = command.executable;
            const std::u8string utf8(name.begin(), name.end());
            return std::filesystem::path{utf8}.is_absolute();
        }

        /** @brief Encode one machine-local child destination for the platform environment. */
        std::string Destination(const std::filesystem::path &path) {
            const auto text = path.u8string();
            return {text.begin(), text.end()};
        }

        /** @brief Derive writable roots from the lease. Never inherit the editor environment. */
        ProcessEnvironment ChildEnvironment(const PlayPreviewChild &child) {
            ProcessEnvironment environment;
            environment.base = ProcessEnvironmentBase::Replace;
            environment.set = {{"HOME", Destination(child.working)},         {"USERPROFILE", Destination(child.working)},
                               {"APPDATA", Destination(child.settings)},     {"XDG_CONFIG_HOME", Destination(child.settings)},
                               {"LOCALAPPDATA", Destination(child.saves)},   {"XDG_STATE_HOME", Destination(child.saves)},
                               {"XDG_CACHE_HOME", Destination(child.cache)}, {"TMPDIR", Destination(child.working)},
                               {"TEMP", Destination(child.working)},         {"TMP", Destination(child.working)}};
            return environment;
        }
    }  // namespace

    /** @brief Workers only publish bounded counters and the first terminal reason. All other state is owner-only. */
    struct PlayPreviewSession::Impl final {
        struct Child final {
            ExternalProcessRequest request;
            std::atomic_uint64_t output{};
            std::atomic_uint64_t errors{};
            std::atomic_bool dispatched{};
            std::atomic_bool finished{};
            bool uncertain{};
            std::jthread worker;
        };

        IPlayPreviewHost &host;
        IExternalProcessRunner &runner;
        Clock::time_point deadline;
        std::unique_ptr<PlayPreviewWorkspace> workspace;
        PlayPreviewSnapshot snapshot;
        CancellationSource cancellation;
        std::atomic<PlayPreviewEnd> terminal{};
        std::array<Child, 9> children;

        Impl(IPlayPreviewHost &authority, IExternalProcessRunner &processes, Clock::time_point limit)
            : host(authority), runner(processes), deadline(limit) {}

        /** @brief Freeze all arguments before the first launch. No shell, borrowed streams or raw output retention. */
        Result<void> Prepare() {
            snapshot.run = workspace->Run();
            snapshot.count = workspace->Children().size();
            const auto &plan = workspace->Plan();
            if (!snapshot.count || snapshot.count != plan.participantCount || snapshot.count > children.size() ||
                plan.profile.kind == PlayTopologyKind::Standalone)
                return Result<void>::Failure(MakeError(PlayTopologyErrors::Invalid));
            for (std::size_t i = 0; i < snapshot.count; ++i) {
                auto selected = host.Prepare(*workspace, i);
                if (selected.HasError())
                    return Result<void>::Failure(selected.ErrorValue());
                auto command = std::move(selected).Value();
                if (!ValidCommand(command))
                    return Result<void>::Failure(MakeError(PlayTopologyErrors::Invalid));
                auto &child = children[i];
                auto &request = child.request;
                request.executable = std::move(command.executable);
                request.arguments = std::move(command.arguments);
                request.workingDirectory = workspace->Children()[i].working;
                request.environment = ChildEnvironment(workspace->Children()[i]);
                request.onOutput = [&child](ProcessOutputLine line) noexcept {
                    auto &counter = line.stream == ProcessOutputStream::StandardOutput ? child.output : child.errors;
                    counter.fetch_add(1, std::memory_order_relaxed);
                };
                snapshot.participants[i].role = plan.participants[i].role;
            }
            return Result<void>::Success();
        }

        /** @brief Cancel siblings immediately even when the owner has not pumped yet. */
        void Cancel(PlayPreviewEnd reason) noexcept {
            auto expected = PlayPreviewEnd::None;
            if (terminal.compare_exchange_strong(expected, reason))
                cancellation.RequestCancellation();
        }

        /** @brief A successful process exit also retires a live multiplayer group. */
        void Launch(std::size_t i) {
            auto &child = children[i];
            child.worker = std::jthread([this, &child] {
                try {
                    const auto token = cancellation.Token();
                    if (!token.IsCancellationRequested()) {
                        child.dispatched.store(true);
                        const auto result = runner.Run(child.request, token);
                        child.uncertain = !RetirementConfirmed(result);
                        Cancel(result.HasError() ? PlayPreviewEnd::LaunchFailed : PlayPreviewEnd::ChildExited);
                    }
                } catch (...) {
                    child.uncertain = true;
                    Cancel(PlayPreviewEnd::LaunchFailed);
                }
                child.finished.store(true);
            });
            snapshot.participants[i].launched = true;
        }

        /** @brief Sample only bounded worker state. Terminal participants cannot remain presented as admitted. */
        PlayPreviewSnapshot Observe() {
            for (std::size_t i = 0; i < snapshot.count; ++i) {
                auto &row = snapshot.participants[i];
                row.outputLines = children[i].output.load();
                row.errorLines = children[i].errors.load();
                row.finished = children[i].finished.load();
                if (row.finished)
                    row.admitted = false;
            }
            return snapshot;
        }

        /** @brief Keep the exclusive listener claim through every join, including rollback during startup. */
        PlayPreviewSnapshot Finish(PlayPreviewEnd reason) {
            if (!workspace)
                return snapshot;
            Cancel(reason);
            for (auto &child : children)
                if (child.worker.joinable())
                    child.worker.join();
            snapshot.end = terminal.load();
            // Keep the listener quarantined if any worker could not confirm tree retirement.
            if (std::ranges::any_of(children, &Child::uncertain) || workspace->Release(workspace->Run()).HasError())
                snapshot.end = PlayPreviewEnd::CleanupFailed;
            workspace.reset();
            snapshot.phase = snapshot.end == PlayPreviewEnd::Stop ? PlayPreviewPhase::Stopped : PlayPreviewPhase::Failed;
            return Observe();
        }

        /** @brief Poll dispatched participants and propose a phase. A host poll can supersede the authority for later launches. */
        PlayPreviewPhase Advance(const auto &authorized) {
            bool allReady = true;
            for (std::size_t i = 0; i < snapshot.count && terminal.load() == PlayPreviewEnd::None; ++i) {
                auto &row = snapshot.participants[i];
                if (!row.launched) {
                    if (!authorized())
                        return snapshot.phase;
                    Launch(i);
                }
                const auto admission = children[i].dispatched.load() ? host.Admission(snapshot.run, i) : PlayPreviewAdmission::Pending;
                if (terminal.load() != PlayPreviewEnd::None)
                    return snapshot.phase;
                if (admission != PlayPreviewAdmission::Ready) {
                    if (admission != PlayPreviewAdmission::Pending || row.admitted)
                        Cancel(PlayPreviewEnd::Refused);
                    if (i == 0)
                        return snapshot.phase;
                    allReady = false;
                } else {
                    row.admitted = true;
                }
            }
            return allReady ? PlayPreviewPhase::Running : PlayPreviewPhase::StartingClients;
        }
    };

    /** @copydoc PlayPreviewSession::Start */
    Started PlayPreviewSession::Start(std::unique_ptr<PlayPreviewWorkspace> workspace, const PlayTopologyCatalog &catalog,
                                      const PlayTopologyUserSettings &user, const PlayTopologyCapabilities &capabilities,
                                      IPlayPreviewHost &host, IExternalProcessRunner &runner, Clock::time_point deadline) {
        if (!workspace || workspace->Children().empty())
            return Started::Failure(MakeError(PlayTopologyErrors::Invalid));
        std::unique_ptr<PlayPreviewSession> session;
        try {
            session.reset(new PlayPreviewSession(std::make_unique<Impl>(host, runner, deadline)));
            auto &impl = *session->impl_;
            impl.workspace = std::move(workspace);
            const auto valid = [&] {
                return Clock::now() < deadline && ValidatePlayTopologyPlan(impl.workspace->Plan(), catalog, user, capabilities).HasValue();
            };
            if (!valid())
                return Started::Failure(MakeError(PlayTopologyErrors::Stale));
            if (const auto prepared = impl.Prepare(); prepared.HasError())
                return Started::Failure(prepared.ErrorValue());
            if (!valid())
                return Started::Failure(MakeError(PlayTopologyErrors::Stale));
            impl.Launch(0);
            return Started::Success(std::move(session));
        } catch (...) {
            if (workspace)
                (void)workspace->Release(workspace->Run());
            return Started::Failure(MakeError(PlayTopologyErrors::Unsupported));
        }
    }

    PlayPreviewSession::PlayPreviewSession(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

    /** @brief Host shutdown drains outstanding children even when no panel is attached. */
    PlayPreviewSession::~PlayPreviewSession() {
        (void)impl_->Finish(PlayPreviewEnd::Stop);
    }

    /** @copydoc PlayPreviewSession::Pump */
    PlayPreviewSnapshot PlayPreviewSession::Pump(const PlayTopologyCatalog &catalog, const PlayTopologyUserSettings &user,
                                                 const PlayTopologyCapabilities &capabilities) {
        auto &impl = *impl_;
        if (!impl.workspace)
            return impl.snapshot;
        const auto authorized = [&] {
            if (impl.terminal.load() != PlayPreviewEnd::None)
                return false;
            if (ValidatePlayTopologyPlan(impl.workspace->Plan(), catalog, user, capabilities).HasError())
                impl.Cancel(PlayPreviewEnd::Stale);
            else if (impl.snapshot.phase != PlayPreviewPhase::Running && Clock::now() >= impl.deadline)
                impl.Cancel(PlayPreviewEnd::Timeout);
            return impl.terminal.load() == PlayPreviewEnd::None;
        };
        try {
            if (authorized()) {
                const auto phase = impl.Advance(authorized);
                // Keep the startup deadline in force through the last admission callback.
                if (authorized())
                    impl.snapshot.phase = phase;
            }
        } catch (...) {
            return impl.Finish(PlayPreviewEnd::LaunchFailed);
        }
        const auto snapshot = impl.Observe();
        const auto reason = impl.terminal.load();
        return reason == PlayPreviewEnd::None ? snapshot : impl.Finish(reason);
    }

    /** @copydoc PlayPreviewSession::Stop */
    Result<PlayPreviewSnapshot> PlayPreviewSession::Stop(PlayPreviewRun run) {
        if (run != impl_->snapshot.run)
            return Result<PlayPreviewSnapshot>::Failure(MakeError(PlayTopologyErrors::Stale));
        return Result<PlayPreviewSnapshot>::Success(impl_->Finish(PlayPreviewEnd::Stop));
    }
}  // namespace Horo::Application
