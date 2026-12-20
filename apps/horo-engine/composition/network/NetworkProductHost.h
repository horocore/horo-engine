#pragma once

#include "HeadlessSceneLoadBoundary.h"
#include "Horo/Application/NetworkDebugger.h"
#include "Horo/Network/NetworkModeComposition.h"
#include "Horo/Runtime/RuntimeHost.h"
#include "NetworkProductComposition.h"
#include "NetworkProductSession.h"

#include <memory>
#include <optional>
#include <span>
#include <thread>

namespace Horo::Application::Internal {
    class ModeParticipant;

    struct NetworkProductHostInputs final {
        const Network::NetworkProjectSettings &project;
        const Network::NetworkProductCapabilityManifest &product;
        const Network::NetworkTargetPackageInventory &inventory;
        const Network::NetworkTargetHostFacts &hostFacts;
        const Network::NetworkTargetRequirements &requirements;
        const Network::NetworkTargetSelection &selection;
        std::uint64_t hostGeneration{};
        std::span<const Network::NetworkModeWorld> worlds;
        Network::NetworkModePresentation presentation{};
        std::shared_ptr<ClientSessionOwner> sessions; /**< Required in network modes; retained through teardown. */
        Network::NetworkWorldCompositionPurpose purpose{Network::NetworkWorldCompositionPurpose::Gameplay};
        std::optional<Network::NetworkWorldBindingSetup> worldBinding; /**< Required for network gameplay, not transport qualification. */
        NetworkFixedParticipantFactory fixedParticipant;               /**< Optional cold factory from the SAME world composition. */
        NetworkNativeRetirementPoll pollRetirement;                    /**< Exact same owner retained until actual native retirement. */
        std::optional<HeadlessSceneTravelLoad> sceneTravelLoad;        /**< Shared candidate load budget for configured Scene travel. */
        NetworkAiHealthSource aiHealth;                                /**< Read-only source from the same configured Scene owners. */
    };

    /** @brief Owner-lane server supervision evidence. No endpoint, credential or player identifier escapes. */
    struct NetworkServerHealth final {
        bool alive{};
        bool ready{};
        bool accepting{};
        bool draining{};
        bool unhealthy{};
        std::size_t peers{};
        std::uint64_t deadline{};
        std::size_t forced{};
        std::optional<Network::NetworkModeRoleView> authority;
    };

    // Application-owned bridge: target admission precedes the canonical runtime lifecycle.
    class NetworkProductHost final {
        struct ConstructionKey final {};

    public:
        [[nodiscard]] static Result<std::unique_ptr<NetworkProductHost>> Create(Clock &clock, const NetworkProductHostInputs &inputs,
                                                                                Network::NetworkModeFactories factories,
                                                                                Network::NetworkTargetDiagnostic *diagnostic = nullptr,
                                                                                std::shared_ptr<NetworkDebuggerService> debugger = nullptr);

        NetworkProductHost(const NetworkProductHost &) = delete;
        NetworkProductHost &operator=(const NetworkProductHost &) = delete;
        NetworkProductHost(ConstructionKey, std::unique_ptr<Runtime::RuntimeHost> runtime, ModeParticipant *mode,
                           std::shared_ptr<NetworkDebuggerService> debugger, NetworkNativeRetirementPoll retirement = {},
                           NetworkAiHealthSource aiHealth = {}) noexcept;
        ~NetworkProductHost() noexcept;

        /** @brief Inspect the process host at an owner safe point, without running a frame.
         * @param scene Exact expected authoritative scene.
         * @return Bounded report, or no report off the owner lane.
         */
        [[nodiscard]] std::optional<NetworkServerHealth> ServerHealth(Runtime::SceneRuntimeId scene) const;
        /** @brief Stop inbound admission, then let existing peers finish before the absolute session tick.
         * @param authority Current server role from the ready report.
         * @param deadline Positive absolute admission-clock tick. Repeated requests cannot extend it.
         * @return True only when this call initiated the drain. Continue driving RunFrame until shutdown.
         */
        [[nodiscard]] bool BeginServerDrain(const Network::NetworkModeRoleView &authority, std::uint64_t deadline);
        [[nodiscard]] Result<void> Startup();
        [[nodiscard]] Result<void> RunFrame();
        /**
         * @brief Queue bounded replacement worlds at the canonical safe point.
         * @param worlds Replacement world inventory copied synchronously.
         * @param admittedClientSession Exact admitted client generation, when required by the selected mode.
         * @return Success, or typed rejection for invalid/overlapping work or an unconsumed prior failure.
         * @details Consume any prior travel failure before issuing another request. A fresh host starts
         * without a result; a stopped host/session owner cannot restart as an independent session.
         */
        [[nodiscard]] Result<void> RequestTravel(std::span<const Network::NetworkModeWorld> worlds,
                                                 std::optional<Network::NetworkOperationGeneration> admittedClientSession = std::nullopt);
        /**
         * @brief Consume a queued-travel failure even after automatic failure teardown or shutdown.
         * @return Original typed failure once, or null when no failure remains. Shutdown discards
         * unexecuted travel without manufacturing a failure and preserves already recorded errors.
         */
        [[nodiscard]] std::optional<Error> TakeTravelFailure();
        /**
         * @brief Retain the exact canonical lifecycle and admit it using the host-selected session clock.
         * @param world Client world receiving the admitted generation.
         * @param session Owned shared canonical lifecycle, already active under the host trust authority.
         * @param connection Exact transport connection generation bound by that lifecycle.
         * @param generation Exact session generation; replacements require a new transport handle.
         * @return Canonical admission result or typed clock, generation, role or lifecycle error.
         */
        [[nodiscard]] Result<void> AdmitClientSession(Network::NetworkModeWorldKind world,
                                                      std::shared_ptr<Network::PeerSessionLifecycle> session,
                                                      Network::ConnectionHandle connection, Network::NetworkOperationGeneration generation);
        /**
         * @brief Borrow the original retained lifecycle terminal until the next admission or destruction.
         * @return Original terminal, or null while no retained lifecycle has terminalized.
         */
        [[nodiscard]] const Network::PeerSessionTerminalSnapshot *ClientSessionTerminal() const noexcept;
        /** @brief Borrow the original outbound transport-attempt terminal through teardown; never implies a peer/session existed. */
        [[nodiscard]] const ClientConnectionAttemptTerminal *ClientConnectionTerminal() const noexcept;
        [[nodiscard]] Result<void> DisconnectClient(Network::NetworkModeWorldKind world, Network::NetworkOperationGeneration generation);
        [[nodiscard]] Result<Network::NetworkModeRoleView> Role(Network::NetworkModeWorldKind world, Runtime::SceneRuntimeId scene) const;
        /** @brief Reads committed AI health for a currently published authority world on the host owner lane. */
        [[nodiscard]] std::optional<HeadlessAiHealth> AiHealth(Network::NetworkModeWorld world) const;
        /** @brief Acquire role-derived permission from the same committed world used by this actual mode host. */
        [[nodiscard]] Result<Network::ReplicationWorldReadLease> AcquireReplication(Network::NetworkModeWorldKind world,
                                                                                    const Network::ReplicationWorldWorkRequest &request,
                                                                                    Network::ReplicationWorldCapability capability) const;
        /** @brief Cooperative callback-safe request through the actual RuntimeHost cancellation authority. */
        void RequestShutdown() const noexcept;
        void Shutdown() noexcept;
        /** @brief Polls exact native ownership after actual service shutdown and caller-owned worker settlement.
         * @return Actual drained state; pending/error retains this host, runtime, callback and image/content owners.
         * @pre Owner lane; caller has cancelled and joined any external Scene/Save/network worker sources. */
        [[nodiscard]] Result<bool> PollShutdown(std::uint32_t maximumNativeRecords);

    private:
        /** @brief Retire only the debugger lifetime captured at host creation. */
        void DetachDebugger() noexcept;
        /** @brief Bound draining before the next owner frame can dispatch network work. */
        [[nodiscard]] bool DrainComplete();
        std::uint64_t drainDeadline_{};
        std::size_t forced_{};
        bool failed_{};
        NetworkNativeRetirementPoll pollRetirement_;
        NetworkAiHealthSource aiHealth_;
        const std::thread::id owner_{std::this_thread::get_id()};
        std::shared_ptr<NetworkDebuggerService> debugger_;
        const Network::NetworkDiagnosticSource diagnosticSource_;
        std::unique_ptr<Runtime::RuntimeHost> runtime_;
        ModeParticipant *mode_{};  // Borrowed from runtime_'s lifecycle participant.
    };
}  // namespace Horo::Application::Internal
