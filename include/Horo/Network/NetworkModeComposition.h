#pragma once

/**
 * @file NetworkModeComposition.h
 * @brief Host-owned, generation-fenced composition of the four runtime network modes.
 */

#include "Horo/Network/NetworkPrefabLifecycle.h"
#include "Horo/Network/NetworkTargetCapabilities.h"
#include "Horo/Network/NetworkWorldBinding.h"
#include "Horo/Network/PeerSessionLifecycle.h"
#include "Horo/Network/ReplicationRoles.h"
#include "Horo/Network/ReplicationWorldLifecycle.h"
#include "Horo/Runtime/FrameScheduler.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace Horo::Network {
    class NetworkWorldBindingController;
    struct NetworkModeHostAccess;
    /** @brief A participant's owner; listen-server worlds are always distinct. */
    enum class NetworkModeWorldKind : std::uint8_t {
        Standalone,
        AuthorityServer,
        Client,
        Count
    };

    /** @brief Closed service vocabulary selected before any factory is invoked. */
    enum class NetworkModeServiceKind : std::uint8_t {
        Transport,
        Session,
        Replication,
        Scene,
        Physics,
        Audio,
        Renderer,
        Gui,
        Input,
        LocalPlayer,
        Count,
    };

    /** @brief Optional presentation features installed by this host, not authority evidence. */
    struct NetworkModePresentation final {
        bool audio{};
        bool renderer{};
        bool gui{};
        bool input{};
        bool localPlayer{};
    };

    /** @brief Unpublished identity supplied by the Scene owner for one world candidate. */
    struct NetworkModeWorld final {
        NetworkModeWorldKind kind{NetworkModeWorldKind::Count};
        Runtime::SceneRuntimeId scene{};
    };

    /** @brief Immutable validated mode and exact world roles for one host generation. */
    struct NetworkModePlan final {
        NetworkProjectRole mode{NetworkProjectRole::Count};
        std::uint64_t hostGeneration{};
        NetworkProductBuildId build{};
        NetworkProductCapabilityRevision productRevision{};
        NetworkHostCapabilityRevision hostRevision{};
        NetworkProjectSettingsRevision projectRevision{};
        NetworkTransportProviderId provider{}; /**< Absent only for standalone. */
        ProtocolVersion protocolVersion{};     /**< Absent only for standalone. */
        NetworkModePresentation presentation{};
        std::array<NetworkModeWorld, 2> worlds{};
        std::size_t worldCount{};
    };

    /**
     * @brief Resolve one complete mode plan from exact admitted package/host/project evidence.
     * @param assessment Pure target assessment for the selected invocation.
     * @param selection Exact selected role and revisions used by the assessment.
     * @param hostGeneration Non-zero current host generation.
     * @param worlds One or two distinct unpublished Scene identities in mode order.
     * @param presentation Explicit optional host capabilities; forbidden in dedicated mode.
     * @return Inert plan or typed failure, without invoking a factory or publishing a role.
     */
    [[nodiscard]] Result<NetworkModePlan> ResolveNetworkModePlan(const NetworkTargetAssessment &assessment,
                                                                 const NetworkTargetSelection &selection, std::uint64_t hostGeneration,
                                                                 std::span<const NetworkModeWorld> worlds,
                                                                 NetworkModePresentation presentation = {});

    /** @brief Weak, Scene-scoped host grant for dynamic object publication through the canonical authority world. */
    class NetworkAuthorityObjectPublication final {
    public:
        NetworkAuthorityObjectPublication() = default;

        /** @brief Checks whether this factory received a binding. @return True while the issuing composition still exists. */
        [[nodiscard]] bool IsBound() const noexcept {
            return !binding_.expired();
        }

        /**
         * @brief Prepares one dynamic mapping change at the Scene structural safe point.
         * @param added Newly reserved members and their admitted schema versions.
         * @param retired Exact Scene members whose existing dynamic mappings should retire.
         * @param cancellation Owning Scene's cancellation token.
         * @return A detached Scene candidate or the typed role, lifecycle or mapping failure.
         * @pre Called by the Scene structural owner on the composition owner lane.
         */
        [[nodiscard]] Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> Prepare(
            std::span<const ReplicationDynamicSceneObject> added, std::span<const Runtime::EntityRef> retired,
            const CancellationToken &cancellation) const;
        /** @brief Resolves an admitted existing entity to its authority identity without copying the mapping. */
        [[nodiscard]] Result<NetworkObjectId> Find(Runtime::EntityRef entity) const;

    private:
        friend class NetworkModeComposition;

        NetworkAuthorityObjectPublication(std::weak_ptr<NetworkWorldBindingController> binding, Runtime::SceneRuntimeId scene) noexcept
            : binding_(std::move(binding)), scene_(scene) {}

        std::weak_ptr<NetworkWorldBindingController> binding_;
        Runtime::SceneRuntimeId scene_;
    };

    /** @brief Weak transfer grant for the exact client Scene that receives authenticated Prefab messages. */
    class NetworkClientPrefabInbox final {
    public:
        NetworkClientPrefabInbox() = default;

        /** @brief Checks for a configured grant. @return True while the issuing composition exists. */
        [[nodiscard]] bool IsBound() const noexcept {
            return !binding_.expired();
        }

        /**
         * @brief Transfers the current Scene's admitted messages at its structural safe point.
         * @param phase The actual host lifecycle phase.
         * @return Ordered owned messages, or the typed stale, unavailable or wrong-phase error.
         */
        [[nodiscard]] Result<std::vector<NetworkPrefabLifecycleRecord>> Take(Runtime::RuntimePhase phase) const;
        /**
         * @brief Binds a received spawn to the exact client Scene group publication.
         * @param spawn Spawn taken from this Scene inbox and retained through later despawn.
         * @param cancellation Owner cancellation for this occurrence.
         * @return Group publication or a typed malformed or unavailable error.
         */
        [[nodiscard]] Result<std::shared_ptr<const Runtime::SceneGroupPublication>> Bind(NetworkPrefabLifecycleRecord spawn,
                                                                                         const CancellationToken &cancellation) const;
        /** @brief Resolves an exact object in the current client world for reconstruction of a relationship. */
        [[nodiscard]] Result<Runtime::EntityRef> Resolve(NetworkSessionGeneration session, NetworkObjectId object) const;

    private:
        friend class NetworkModeComposition;

        NetworkClientPrefabInbox(std::weak_ptr<NetworkWorldBindingController> binding, Runtime::SceneRuntimeId scene) noexcept
            : binding_(std::move(binding)), scene_(scene) {}

        std::weak_ptr<NetworkWorldBindingController> binding_;
        Runtime::SceneRuntimeId scene_;
    };

    /** @brief Factory request, with Count world kind for process-scoped services. */
    struct NetworkModeServiceRequest final {
        NetworkModeServiceKind service{NetworkModeServiceKind::Count};
        NetworkProjectRole mode{NetworkProjectRole::Count};
        NetworkTransportProviderId provider{};
        NetworkModeWorldKind world{NetworkModeWorldKind::Count};
        Runtime::SceneRuntimeId scene{};
        NetworkAuthorityObjectPublication authorityObjects; /**< Grant for the exact authority Gameplay owner only. */
        NetworkClientPrefabInbox prefabInbox;               /**< Grant for the exact configured client Scene owner only. */
    };

    /** @brief Copy of the declared authored mappings from a committed authority Scene. */
    struct NetworkAuthoredSceneProjection final {
        std::vector<ReplicationAuthoredSceneObject> objects;
        CancellationToken cancellation;
    };

    /** @brief A borrowed host service facade; concrete backend and gameplay types stay at the host boundary. */
    class INetworkModeService {
    public:
        virtual ~INetworkModeService() = default;
        /** @brief Prepare owned state without external publication. */
        [[nodiscard]] virtual Result<void> Prepare() = 0;
        /** @brief Activate after all services prepared; world publication remains host-controlled. */
        [[nodiscard]] virtual Result<void> Activate() = 0;

        /**
         * @brief Copies authored mappings after the selected Scene and all dependent owners activate.
         * @return Exact committed Scene projection, or the error that prevents world publication.
         * @details Called on the owner lane only for the authority Scene service during startup or travel.
         * The default supplies an empty declaration set for existing products.
         */
        [[nodiscard]] virtual Result<NetworkAuthoredSceneProjection> CaptureAuthoredScene() const {
            return Result<NetworkAuthoredSceneProjection>::Success({});
        }

        /** @brief Participate in a canonical non-fixed runtime phase without defining an alternate schedule. */
        [[nodiscard]] virtual Result<void> RunPhase(Runtime::RuntimePhase phase) = 0;
        /** @brief Advance one exact host-issued fixed tick. */
        [[nodiscard]] virtual Result<void> RunFixedTick(const Runtime::FixedStepContext &context) = 0;
        /** @brief Revoke admission and release state; safe after partial preparation and repeated calls. */
        virtual void Shutdown() noexcept = 0;
    };

    /** @brief Host-owned factory; no concrete transport is linked by NetworkRuntime itself. */
    using NetworkModeServiceFactory = std::function<Result<std::unique_ptr<INetworkModeService>>(const NetworkModeServiceRequest &)>;

    /** @brief Exact factories supplied at the application composition root. */
    struct NetworkModeFactories final {
        std::array<NetworkModeServiceFactory, static_cast<std::size_t>(NetworkModeServiceKind::Count)> services{};
    };

    /** @brief Immutable gameplay role evidence, never a transferable object authority grant. */
    struct NetworkModeRoleView final {
        std::uint64_t hostGeneration{};
        Runtime::SceneRuntimeId scene{};
        ReplicationExecutionRole role{ReplicationExecutionRole::Count};
        std::optional<NetworkOperationGeneration> session;
        ReplicationAuthorityEpoch authority{};
        std::optional<NetworkSessionGeneration> worldSession; /**< Canonical published world occurrence, distinct from peer session. */
    };

    /**
     * @brief One owner-thread mode lifecycle; each mode shares the same service and phase path.
     * @details Factories are invoked only after a complete plan and factory set validate. Views publish only
     * after every participant activates. Shutdown revokes views before destroying services in reverse order.
     */
    class NetworkModeComposition final {
    public:
        /** @brief Create a stopped composition without constructing services. */
        [[nodiscard]] static Result<NetworkModeComposition> Create(
            NetworkModePlan plan, NetworkModeFactories factories,
            NetworkWorldCompositionPurpose purpose = NetworkWorldCompositionPurpose::Gameplay,
            std::optional<NetworkWorldBindingSetup> binding = std::nullopt);
        NetworkModeComposition(const NetworkModeComposition &) = delete;
        NetworkModeComposition &operator=(const NetworkModeComposition &) = delete;
        NetworkModeComposition(NetworkModeComposition &&) noexcept;
        NetworkModeComposition &operator=(NetworkModeComposition &&) = delete;
        ~NetworkModeComposition() noexcept;

        /** @brief Construct, prepare and activate exactly the selected service set, or unwind it. */
        [[nodiscard]] Result<void> Start();
        /** @brief Dispatch the canonical runtime phase to currently active participants. */
        [[nodiscard]] Result<void> RunPhase(Runtime::RuntimePhase phase, std::uint64_t completedSimulationTick = 0,
                                            const CancellationToken &cancellation = {});
        /** @brief Dispatch one exact canonical fixed tick to active participants. */
        [[nodiscard]] Result<void> RunFixedTick(const Runtime::FixedStepContext &context);
        /** @brief Publish a client session only after the peer lifecycle admits exact active evidence. */
        [[nodiscard]] Result<void> AdmitClientSession(NetworkModeWorldKind world, std::shared_ptr<PeerSessionLifecycle> session,
                                                      ConnectionHandle connection, NetworkOperationGeneration generation,
                                                      std::uint64_t nowTick);
        /** @brief Revoke only the matching client session; never promote it to standalone or transfer server authority. */
        [[nodiscard]] Result<void> DisconnectClient(NetworkModeWorldKind world, NetworkOperationGeneration generation);
        /** @brief Atomically replace Scene generations for all worlds at the host lifecycle safe point. */
        [[nodiscard]] Result<void> Travel(std::span<const NetworkModeWorld> replacements, Runtime::RuntimePhase phase,
                                          std::optional<NetworkOperationGeneration> admittedClientSession = std::nullopt);

        /** @brief Whether one prepared world/service aggregate is waiting for authenticated commit. */
        [[nodiscard]] bool TravelInProgress() const noexcept {
            return travelPending_;
        }

        /** @brief Consume one asynchronous travel preparation/commit failure without retiring the old published aggregate. */
        [[nodiscard]] std::optional<Error> TakeTravelFailure();
        /** @brief Acquire current world-scoped role evidence; stale Scene identities fail. */
        [[nodiscard]] Result<NetworkModeRoleView> Role(NetworkModeWorldKind world, Runtime::SceneRuntimeId scene) const;
        /** @brief Acquire actual phase/tick role permission from the canonical published world. */
        [[nodiscard]] Result<ReplicationWorldReadLease> AcquireReplication(NetworkModeWorldKind world,
                                                                           const ReplicationWorldWorkRequest &request,
                                                                           ReplicationWorldCapability capability) const;
        /** @brief Revalidate a copied role view before a privileged owner operation. */
        [[nodiscard]] Result<void> ValidateRole(const NetworkModeRoleView &view) const;
        /** @brief Idempotently revoke views before releasing all participants. */
        void Shutdown() noexcept;
        /** @brief Whether service startup completed and admission may proceed, independently of world publication. */
        [[nodiscard]] bool ServicesStarted() const noexcept;
        /** @brief Whether this host has published all selected worlds. */
        [[nodiscard]] bool Active() const noexcept;
        /** @brief Reads a live client object's initial ownership fact after its complete baseline has published.
         * @param scene Exact active client Scene.
         * @param session Exact bound world occurrence.
         * @param object Exact mapped object.
         * @return Initial ownership or a typed pending/stale error. This immutable fact does not grant current ownership. */
        [[nodiscard]] Result<ReplicationInitialOwnership> InitialClientOwnership(Runtime::SceneRuntimeId scene,
                                                                                 NetworkSessionGeneration session,
                                                                                 NetworkObjectId object) const;
        /** @brief Reads the last confirmed client projection on an active negotiated ownership lane.
         * @param scene Exact active replica Scene.
         * @param session Exact bound world occurrence.
         * @param object Exact live identity in the acknowledged roster.
         * @return Projected role evidence, never authority to submit commands. Pending during a handoff. */
        [[nodiscard]] Result<ReplicationInitialOwnership> CurrentClientOwnership(Runtime::SceneRuntimeId scene,
                                                                                 NetworkSessionGeneration session,
                                                                                 NetworkObjectId object) const;

    private:
        friend struct NetworkModeHostAccess;

        struct Entry final {
            NetworkModeServiceRequest request{};
            std::unique_ptr<INetworkModeService> service;
        };

        NetworkModeComposition(NetworkModePlan plan, NetworkModeFactories factories, NetworkWorldCompositionPurpose purpose,
                               std::shared_ptr<NetworkWorldBindingController> binding) noexcept;
        [[nodiscard]] static bool WorldShapeMatches(NetworkProjectRole mode, std::span<const NetworkModeWorld> worlds) noexcept;
        [[nodiscard]] NetworkModeServiceRequest Request(const NetworkModePlan &plan, NetworkModeServiceKind service,
                                                        const NetworkModeWorld *world = nullptr) const noexcept;
        /** @brief Retain even a late factory result for rollback, stopping before the next service on shutdown. */
        [[nodiscard]] Result<void> AppendEntry(const NetworkModeServiceRequest &request);
        [[nodiscard]] Result<void> BuildEntries();
        /** @brief Selects the exact authority Scene service from a complete, activated set. */
        [[nodiscard]] static Result<NetworkAuthoredSceneProjection> CaptureAuthoredScene(std::span<const Entry> entries,
                                                                                         NetworkModeWorldKind kind);
        /** @brief Captures both admitted projections before staging the associated local world or travel candidates. */
        [[nodiscard]] Result<void> StageBoundWorlds(std::span<const Entry> entries, std::span<const NetworkModeWorld> replacements = {});
        /** @brief Drain after any executing startup callback has returned, including partial startup failure. */
        void FinishShutdown() noexcept;
        void ReleaseEntries() noexcept;
        [[nodiscard]] std::size_t WorldIndex(NetworkModeWorldKind kind) const noexcept;
        /** @brief Check topology, generations and session before invoking any service callback. */
        [[nodiscard]] Result<void> ValidateTravel(std::span<const NetworkModeWorld> requested, Runtime::RuntimePhase phase,
                                                  std::optional<NetworkOperationGeneration> admittedClientSession) const;
        /** @brief Complete both service phases in order and stop before the next callback on shutdown. */
        [[nodiscard]] Result<void> ActivateServices(std::span<Entry> entries);
        [[nodiscard]] Result<void> AppendTravelEntry(std::array<Entry, 5> &prepared, std::size_t &count,
                                                     const NetworkModeServiceRequest &request);
        [[nodiscard]] Result<std::size_t> PrepareTravelEntries(std::span<const NetworkModeWorld> replacements,
                                                               std::array<Entry, 5> &prepared);
        static void DiscardTravelEntries(std::array<Entry, 5> &prepared, std::size_t count) noexcept;
        void CommitTravelEntries(std::span<const NetworkModeWorld> replacements, std::array<Entry, 5> &prepared,
                                 std::size_t count) noexcept;

        [[nodiscard]] Result<void> AdvanceTravel(Runtime::RuntimePhase phase, std::uint64_t localSimulationTick,
                                                 const CancellationToken &cancellation);
        NetworkModePlan plan_;
        NetworkModeFactories factories_;
        NetworkWorldCompositionPurpose purpose_;
        std::shared_ptr<NetworkWorldBindingController> binding_;
        std::array<Entry, 24> entries_{};
        std::size_t entryCount_{};
        std::array<Entry, 5> travelEntries_{};
        std::array<NetworkModeWorld, 2> travelWorlds_{};
        std::size_t travelEntryCount_{};
        std::optional<Error> travelFailure_;
        bool preparingTravel_{}; /**< Synchronous factory and activation callbacks are in progress. */
        bool travelPending_{};
        std::array<std::optional<NetworkOperationGeneration>, 2> sessions_{};
        std::array<std::optional<NetworkOperationGeneration>, 2> lastSessions_{};
        bool starting_{}; /**< Startup owns service lifetimes until its callbacks unwind. */
        bool started_{};
        bool stopped_{};
    };
}  // namespace Horo::Network
