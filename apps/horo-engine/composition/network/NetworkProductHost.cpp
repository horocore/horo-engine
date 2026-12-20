#include "NetworkProductHost.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>
#include <array>
#include <exception>
#include <utility>

namespace Horo::Application::Internal {
    /** @brief Reconciles transport-produced terminals at the existing Session boundary before world services. */
    class SessionBoundaryService final : public Network::INetworkModeService {
    public:
        SessionBoundaryService(std::unique_ptr<Network::INetworkModeService> service, std::shared_ptr<ClientSessionOwner> sessions)
            : service_(std::move(service)), sessions_(std::move(sessions)) {}

        Result<void> Prepare() override {
            return service_->Prepare();
        }

        Result<void> Activate() override {
            return service_->Activate();
        }

        Result<void> RunPhase(const Runtime::RuntimePhase phase) override {
            if (phase == Runtime::RuntimePhase::NetworkPoll) {
                if (auto reconciled = sessions_->Reconcile(); reconciled.HasError())
                    return reconciled;
            }
            auto advanced = service_->RunPhase(phase);
            if (phase == Runtime::RuntimePhase::NetworkPoll) {
                if (auto reconciled = sessions_->Reconcile(); reconciled.HasError())
                    return reconciled;
            }
            return advanced;
        }

        Result<void> RunFixedTick(const Runtime::FixedStepContext &context) override {
            return service_->RunFixedTick(context);
        }

        void Shutdown() noexcept override {
            service_->Shutdown();
        }

    private:
        std::unique_ptr<Network::INetworkModeService> service_;
        std::shared_ptr<ClientSessionOwner> sessions_;
    };

    class ModeParticipant final : public Runtime::RuntimeLifecycleParticipant {
    public:
        ModeParticipant(Network::NetworkModeComposition mode, std::shared_ptr<ClientSessionOwner> sessions,
                        std::unique_ptr<Runtime::RuntimeLifecycleParticipant> fixed,
                        std::optional<HeadlessSceneTravelLoad> travelLoad) noexcept
            : mode_(std::move(mode)), sessions_(std::move(sessions)), fixed_(std::move(fixed)), travelLoad_(travelLoad) {
            sessions_->Bind(mode_);
        }

        ~ModeParticipant() override {
            Shutdown();
        }

        ClientSessionOwner &Sessions() noexcept {
            return *sessions_;
        }

        Network::NetworkModeComposition &Mode() noexcept {
            return mode_;
        }

        /** @brief A queued or staged world migration cannot be advertised as a stable ready generation. */
        bool ChangingWorlds() const noexcept {
            return pending_ || mode_.TravelInProgress();
        }

        Result<void> RequestTravel(const std::span<const Network::NetworkModeWorld> worlds,
                                   const std::optional<Network::NetworkOperationGeneration> session) {
            if (auto reconciled = sessions_->Reconcile(); reconciled.HasError())
                return reconciled;
            if (!mode_.Active())
                return Result<void>::Failure(
                    MakeError(Network::NetworkErrors::NetworkModeUnavailable, "A stopped product cannot request travel."));
            if (ChangingWorlds() || travelFailure_ || worlds.empty() || worlds.size() > nextWorlds_.size())
                return Result<void>::Failure(
                    MakeError(Network::NetworkErrors::NetworkModeInvalid, "Invalid or overlapping travel request."));
            std::ranges::copy(worlds, nextWorlds_.begin());
            nextWorldCount_ = worlds.size();
            nextSession_ = session;
            pending_ = true;
            return Result<void>::Success();
        }

        std::optional<Error> TakeTravelFailure() noexcept {
            return std::exchange(travelFailure_, std::nullopt);
        }

        Result<void> Startup(const CancellationToken &cancellation) override {
            if (cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkModeShuttingDown));
            if (fixed_) {
                auto started = fixed_->Startup(cancellation);
                if (started.HasError())
                    return started;
            }
            return mode_.Start();
        }

        Result<void> OnPhase(Runtime::RuntimePhase phase, const Runtime::FrameContext &frame) override {
            if (auto prepared = PreparePhase(phase, frame); prepared.HasError())
                return FailPhase(prepared.ErrorValue());
            if (auto advanced = mode_.RunPhase(phase, frame.completedSimulationTick, frame.cancellation); advanced.HasError())
                return FailPhase(advanced.ErrorValue());
            if (auto failed = mode_.TakeTravelFailure(); failed && !travelFailure_)
                travelFailure_ = std::move(failed);
            return phase == Runtime::RuntimePhase::CommitDeferredLifecycleChanges && pending_ ? AdvanceQueuedTravel(frame.cancellation)
                                                                                              : Result<void>::Success();
        }

        Result<void> OnFixedUpdate(const Runtime::FixedStepContext &context) override {
            if (auto reconciled = sessions_->Reconcile(); reconciled.HasError())
                return reconciled;
            if (fixed_) {
                auto begun = fixed_->OnFixedUpdate(context);
                if (begun.HasError())
                    return begun;
            }
            return mode_.RunFixedTick(context);
        }

        Result<void> PrepareFixedCommit(const Runtime::FixedStepContext &context) override {
            return fixed_ ? fixed_->PrepareFixedCommit(context) : Result<void>::Success();
        }

        void CommitFixedUpdate(const Runtime::FixedStepContext &context) noexcept override {
            if (fixed_)
                fixed_->CommitFixedUpdate(context);
        }

        void AbortFixedUpdate(const Runtime::FixedStepContext &context) noexcept override {
            if (fixed_)
                fixed_->AbortFixedUpdate(context);
        }

        void Shutdown() noexcept override {
            pending_ = false;
            // Failure teardown must preserve the original queued-travel diagnostic for the caller.
            sessions_->Shutdown();
            mode_.Shutdown();
            if (fixed_)
                fixed_->Shutdown();
        }

    private:
        Result<void> PreparePhase(Runtime::RuntimePhase phase, const Runtime::FrameContext &frame) {
            if (fixed_) {
                auto forwarded = fixed_->OnPhase(phase, frame);
                if (forwarded.HasError())
                    return forwarded;
            }
            if (auto reconciled = sessions_->Reconcile(); reconciled.HasError())
                return reconciled;
            return phase == Runtime::RuntimePhase::NetworkPoll ? sessions_->BeginPoll() : Result<void>::Success();
        }

        Result<void> AdvanceQueuedTravel(const CancellationToken &cancellation) {
            pending_ = false;
            if (auto reconciled = sessions_->Reconcile(); reconciled.HasError())
                return reconciled;
            if (travelLoad_)
                travelLoad_->boundary = {cancellation, std::chrono::steady_clock::now() + travelLoad_->timeout};
            if (auto traveled = mode_.Travel({nextWorlds_.data(), nextWorldCount_}, Runtime::RuntimePhase::CommitDeferredLifecycleChanges,
                                             nextSession_);
                traveled.HasError())
                travelFailure_ = traveled.ErrorValue();
            return Result<void>::Success();
        }

        Result<void> FailPhase(const Error &error) {
            if (pending_) {
                pending_ = false;
                travelFailure_ = error;
            }
            return Result<void>::Failure(error);
        }

        Network::NetworkModeComposition mode_;
        std::shared_ptr<ClientSessionOwner> sessions_;
        std::unique_ptr<Runtime::RuntimeLifecycleParticipant> fixed_;
        std::optional<HeadlessSceneTravelLoad> travelLoad_;
        std::array<Network::NetworkModeWorld, 2> nextWorlds_{};
        std::size_t nextWorldCount_{};
        std::optional<Network::NetworkOperationGeneration> nextSession_;
        std::optional<Error> travelFailure_;
        bool pending_{};
    };

    namespace {
        Result<Network::NetworkModePlan> PrepareProductPlan(const NetworkProductHostInputs &inputs,
                                                            Network::NetworkTargetDiagnostic *diagnostic) {
            if (inputs.selection.role != Network::NetworkProjectRole::Standalone) {
                if (const auto complete = Network::RequireCompleteNetworkReplicationInventory(inputs.project); complete.HasError())
                    return Result<Network::NetworkModePlan>::Failure(complete.ErrorValue());
            }
            const auto assessment = Network::AssessNetworkTarget(inputs.project, inputs.product, inputs.inventory, inputs.hostFacts,
                                                                 inputs.requirements, inputs.selection);
            if (diagnostic != nullptr)
                *diagnostic = assessment.diagnostic;
            if (!assessment.Admitted())
                return Result<Network::NetworkModePlan>::Failure(MakeError(Network::NetworkErrors::NetworkModeUnavailable,
                                                                           "Product, package, host or project does not admit this mode."));
            return Network::ResolveNetworkModePlan(assessment, inputs.selection, inputs.hostGeneration, inputs.worlds, inputs.presentation);
        }

        /** @brief Check that the selected per-peer Snapshot allowance fits the authored project profile. */
        bool FitsSnapshotBudget(const NetworkProductHostInputs &inputs) {
            if (!inputs.worldBinding || !inputs.worldBinding->policy.stateUpdates)
                return true;
            const auto &route = *inputs.worldBinding->policy.stateUpdates;
            const auto &profile = inputs.project.Profile();
            return route.maximumMessagesPerTick <= profile.maxMessagesPerConnectionPerTick.value &&
                   route.maximumBytesPerTick <= profile.burstBytesPerConnection.value &&
                   route.maximumBytesPerTick <= profile.maxUnreliableQueuedBytesPerConnection.value;
        }

        Result<std::unique_ptr<Runtime::RuntimeLifecycleParticipant>> PrepareFixedParticipant(const NetworkProductHostInputs &inputs,
                                                                                              Runtime::RuntimeDispatchSource source) {
            using Return = Result<std::unique_ptr<Runtime::RuntimeLifecycleParticipant>>;
            if (!inputs.fixedParticipant)
                return Return::Success(nullptr);
            auto created = inputs.fixedParticipant(std::move(source));
            if (created.HasError())
                return created;
            if (!created.Value())
                return Return::Failure(MakeError(Network::NetworkErrors::NetworkModeInvalid));
            return created;
        }

        /** @brief Install one session boundary only after host target and mode admission have succeeded. */
        Result<std::shared_ptr<ClientSessionOwner>> PrepareSessionOwner(const NetworkProductHostInputs &inputs,
                                                                        Network::NetworkModeFactories &factories) {
            auto sessions = inputs.selection.role == Network::NetworkProjectRole::Standalone ? std::make_shared<ClientSessionOwner>(nullptr)
                                                                                             : inputs.sessions;
            if (inputs.selection.role != Network::NetworkProjectRole::Standalone) {
                if (!sessions)
                    return Result<std::shared_ptr<ClientSessionOwner>>::Failure(MakeError(Network::NetworkErrors::NetworkLifecycleInvalid));
                if (auto valid = sessions->Validate(); valid.HasError())
                    return Result<std::shared_ptr<ClientSessionOwner>>::Failure(valid.ErrorValue());
            }
            if (auto &sessionFactory = factories.services[static_cast<std::size_t>(Network::NetworkModeServiceKind::Session)];
                sessionFactory) {
                sessionFactory = [original = std::move(sessionFactory), sessions](const Network::NetworkModeServiceRequest &request) {
                    auto service = original(request);
                    if (service.HasError())
                        return service;
                    if (!service.Value())
                        return Result<std::unique_ptr<Network::INetworkModeService>>::Failure(
                            MakeError(Network::NetworkErrors::NetworkModeUnavailable));
                    return Result<std::unique_ptr<Network::INetworkModeService>>::Success(
                        std::make_unique<SessionBoundaryService>(std::move(service).Value(), sessions));
                };
            }
            return Result<std::shared_ptr<ClientSessionOwner>>::Success(std::move(sessions));
        }
    }  // namespace

    NetworkProductHost::NetworkProductHost(ConstructionKey, std::unique_ptr<Runtime::RuntimeHost> runtime, ModeParticipant *mode,
                                           std::shared_ptr<NetworkDebuggerService> debugger, NetworkNativeRetirementPoll retirement,
                                           NetworkAiHealthSource aiHealth) noexcept
        : pollRetirement_(std::move(retirement)), aiHealth_(std::move(aiHealth)), debugger_(std::move(debugger)),
          diagnosticSource_(debugger_ ? debugger_->Producer().Source() : Network::NetworkDiagnosticSource{}), runtime_(std::move(runtime)),
          mode_(mode) {}

    NetworkProductHost::~NetworkProductHost() noexcept {
        try {
            Shutdown();
            auto retired = PollShutdown(64);
            if (retired.HasError() || !retired.Value())
                std::terminate();
        } catch (const std::exception &) {
            std::terminate();
        }
    }

    Result<std::unique_ptr<NetworkProductHost>> NetworkProductHost::Create(Clock &clock, const NetworkProductHostInputs &inputs,
                                                                           Network::NetworkModeFactories factories,
                                                                           Network::NetworkTargetDiagnostic *diagnostic,
                                                                           std::shared_ptr<NetworkDebuggerService> debugger) {
        if (inputs.sceneTravelLoad && !IsHeadlessSceneLoadTimeoutValid(inputs.sceneTravelLoad->timeout))
            return Result<std::unique_ptr<NetworkProductHost>>::Failure(MakeError(HeadlessSceneLoadErrors::Invalid));
        if (!FitsSnapshotBudget(inputs))
            return Result<std::unique_ptr<NetworkProductHost>>::Failure(MakeError(Network::NetworkErrors::AdmissionPolicyInvalid));
        auto plan = PrepareProductPlan(inputs, diagnostic);
        if (plan.HasError())
            return Result<std::unique_ptr<NetworkProductHost>>::Failure(plan.ErrorValue());
        auto sessions = PrepareSessionOwner(inputs, factories);
        if (sessions.HasError())
            return Result<std::unique_ptr<NetworkProductHost>>::Failure(sessions.ErrorValue());
        auto composition =
            Network::NetworkModeComposition::Create(std::move(plan).Value(), std::move(factories), inputs.purpose, inputs.worldBinding);
        if (composition.HasError())
            return Result<std::unique_ptr<NetworkProductHost>>::Failure(composition.ErrorValue());
        auto runtime = Runtime::RuntimeHost::Create(clock);
        if (runtime.HasError())
            return Result<std::unique_ptr<NetworkProductHost>>::Failure(runtime.ErrorValue());
        auto fixed = PrepareFixedParticipant(inputs, runtime.Value()->DispatchSource());
        if (fixed.HasError())
            return Result<std::unique_ptr<NetworkProductHost>>::Failure(std::move(fixed).ErrorValue());
        auto participant = std::make_unique<ModeParticipant>(std::move(composition).Value(), std::move(sessions).Value(),
                                                             std::move(fixed).Value(), inputs.sceneTravelLoad);
        auto *mode = participant.get();
        if (auto added = runtime.Value()->AddParticipant(std::move(participant)); added.HasError())
            return Result<std::unique_ptr<NetworkProductHost>>::Failure(added.ErrorValue());
        return Result<std::unique_ptr<NetworkProductHost>>::Success(
            std::make_unique<NetworkProductHost>(ConstructionKey{}, std::move(runtime).Value(), mode, std::move(debugger),
                                                 inputs.pollRetirement, inputs.aiHealth));
    }

    /** @copydoc NetworkProductHost::ServerHealth */
    std::optional<NetworkServerHealth> NetworkProductHost::ServerHealth(Runtime::SceneRuntimeId scene) const {
        if (std::this_thread::get_id() != owner_)
            return std::nullopt;
        using enum Runtime::RuntimeLifecycleState;
        const auto state = runtime_->State();
        const auto &sessions = mode_->Sessions();
        NetworkServerHealth report;
        report.deadline = drainDeadline_;
        report.forced = forced_;
        report.alive = state != Stopped;
        report.unhealthy = failed_ || sessions.listenerFailed_;
        report.draining = report.alive && (sessions.stopRequested_.load() || state == Stopping);
        const auto server = sessions.server_.lock();
        if (!server || state != Running)
            return report;
        const auto admission = server->ServerAdmission();
        report.peers = admission.peers;
        if (!admission.available || !sessions.listening_ || report.unhealthy || report.draining || mode_->ChangingWorlds())
            return report;
        const auto role = mode_->Mode().Role(Network::NetworkModeWorldKind::AuthorityServer, scene);
        if (role.HasValue()) {
            report.authority = role.Value();
            report.ready = true;
            report.accepting = admission.accepting;
        }
        return report;
    }

    /** @copydoc NetworkProductHost::BeginServerDrain */
    bool NetworkProductHost::BeginServerDrain(const Network::NetworkModeRoleView &authority, std::uint64_t deadline) {
        const auto report = ServerHealth(authority.scene);
        if (!report || !report->ready || authority.role != Network::ReplicationExecutionRole::AuthorityServer ||
            mode_->Mode().ValidateRole(authority).HasError())
            return false;
        auto &sessions = mode_->Sessions();
        const auto now = sessions.Sample(false);
        if (now.HasError()) {
            // The admission clock latches failure. Withdraw readiness before another supervisor can sample it.
            failed_ = true;
            sessions.StopAccepting();
            return false;
        }
        if (deadline < now.Value())
            return false;
        sessions.StopAccepting();
        drainDeadline_ = deadline;
        return true;
    }

    /** @copydoc NetworkProductHost::DrainComplete */
    bool NetworkProductHost::DrainComplete() {
        auto &sessions = mode_->Sessions();
        const auto server = sessions.server_.lock();
        const auto load = server ? server->ServerAdmission() : Network::NetworkServerAdmission{};
        if (!load.peers)
            return true;
        const auto now = sessions.Sample(false);
        if (now.HasValue() && now.Value() < drainDeadline_)
            return false;
        failed_ |= now.HasError();
        forced_ = load.peers;
        return true;
    }

    Result<void> NetworkProductHost::Startup() {
        const bool initializing = runtime_->State() == Runtime::RuntimeLifecycleState::Created && !mode_->Sessions().stopRequested_.load();
        auto started = runtime_->Startup();
        if (started.HasError() && initializing)
            failed_ = true;
        if (debugger_ && started.HasValue())
            (void)debugger_->Publish(diagnosticSource_);
        return started;
    }

    Result<void> NetworkProductHost::RunFrame() {
        if (drainDeadline_ && DrainComplete()) {
            Shutdown();
            return Result<void>::Failure(MakeError(Network::NetworkErrors::SessionShuttingDown));
        }
        const bool requested = mode_->Sessions().stopRequested_.load();
        auto advanced = runtime_->RunFrame();
        if (advanced.HasError() && !requested)
            failed_ = true;
        if (debugger_ && advanced.HasValue())
            (void)debugger_->Publish(diagnosticSource_);
        return advanced;
    }

    Result<void> NetworkProductHost::RequestTravel(const std::span<const Network::NetworkModeWorld> worlds,
                                                   const std::optional<Network::NetworkOperationGeneration> session) {
        if (mode_->Sessions().stopRequested_.load())
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkModeShuttingDown));
        auto requested = mode_->RequestTravel(worlds, session);
        // Travel revokes the old scene publication before any replacement scene is exposed.
        if (requested.HasValue())
            DetachDebugger();
        return requested;
    }

    /** @copydoc NetworkProductHost::TakeTravelFailure */
    std::optional<Error> NetworkProductHost::TakeTravelFailure() {
        return mode_->TakeTravelFailure();
    }

    /** @copydoc NetworkProductHost::AdmitClientSession */
    Result<void> NetworkProductHost::AdmitClientSession(const Network::NetworkModeWorldKind world,
                                                        std::shared_ptr<Network::PeerSessionLifecycle> session,
                                                        const Network::ConnectionHandle connection,
                                                        const Network::NetworkOperationGeneration generation) {
        return mode_->Sessions().Admit(world, std::move(session), connection, generation);
    }

    /** @copydoc NetworkProductHost::ClientConnectionTerminal */
    const ClientConnectionAttemptTerminal *NetworkProductHost::ClientConnectionTerminal() const noexcept {
        return mode_->Sessions().ConnectionAttemptTerminal();
    }

    Result<void> NetworkProductHost::DisconnectClient(const Network::NetworkModeWorldKind world,
                                                      const Network::NetworkOperationGeneration generation) {
        return mode_->Sessions().Disconnect(world, generation);
    }

    /** @copydoc NetworkProductHost::ClientSessionTerminal */
    const Network::PeerSessionTerminalSnapshot *NetworkProductHost::ClientSessionTerminal() const noexcept {
        return mode_->Sessions().Terminal();
    }

    Result<Network::NetworkModeRoleView> NetworkProductHost::Role(const Network::NetworkModeWorldKind world,
                                                                  const Runtime::SceneRuntimeId scene) const {
        return mode_->Mode().Role(world, scene);
    }

    /** @copydoc NetworkProductHost::AiHealth */
    std::optional<HeadlessAiHealth> NetworkProductHost::AiHealth(const Network::NetworkModeWorld world) const {
        if (std::this_thread::get_id() != owner_ || !aiHealth_ || world.kind == Network::NetworkModeWorldKind::Client ||
            Role(world.kind, world.scene).HasError())
            return std::nullopt;
        return aiHealth_(world, runtime_->Statistics().completedSimulationTick);
    }

    /** @copydoc NetworkProductHost::AcquireReplication */
    Result<Network::ReplicationWorldReadLease> NetworkProductHost::AcquireReplication(
        const Network::NetworkModeWorldKind world, const Network::ReplicationWorldWorkRequest &request,
        const Network::ReplicationWorldCapability capability) const {
        return mode_->Mode().AcquireReplication(world, request, capability);
    }

    void NetworkProductHost::RequestShutdown() const noexcept {
        mode_->Sessions().stopRequested_.store(true);
        if (runtime_)
            runtime_->RequestShutdown();
    }

    /** @copydoc NetworkProductHost::PollShutdown */
    Result<bool> NetworkProductHost::PollShutdown(std::uint32_t maximumNativeRecords) {
        Shutdown();
        if (runtime_ && runtime_->State() != Runtime::RuntimeLifecycleState::Stopped)
            return Result<bool>::Success(false);
        if (!pollRetirement_)
            return Result<bool>::Success(true);
        return pollRetirement_(maximumNativeRecords);
    }

    /** @copydoc NetworkProductHost::DetachDebugger */
    void NetworkProductHost::DetachDebugger() noexcept {
        if (debugger_ && debugger_->Producer().Source() == diagnosticSource_)
            debugger_->Producer().Detach();
    }

    void NetworkProductHost::Shutdown() noexcept {
        mode_->Sessions().StopAccepting();
        DetachDebugger();
        if (runtime_ != nullptr)
            runtime_->Shutdown();
    }
}  // namespace Horo::Application::Internal
