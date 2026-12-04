#pragma once

/** @file PrefabSpawnService.h
 * @brief Bounded tick-addressed cooked prefab operations and revocable Gameplay
 * capability.
 */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Prefab/PrefabPersistenceOwner.h"
#include "Horo/Prefab/PrefabTemplateProvider.h"
#include "Horo/Prefab/PrefabValueOverrideTypes.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Gameplay {
    class ComponentRegistry;
}

namespace Horo::Prefab {
    class PrefabSpawnService;
    class PrefabValueSchemaSnapshot;

    /** @brief Host owner of optional state published with an exact cooked Prefab occurrence. */
    class IPrefabGroupPublicationOwner {
    public:
        virtual ~IPrefabGroupPublicationOwner() = default;
        /**
         * @brief Binds verified recipe provenance to an occurrence before structural submission.
         * @param recipe Prepared cooked template and ordered member provenance, borrowed for this call.
         * @param request Exact admitted spawn intent, borrowed for this call.
         * @param projected Typed projected components in cooked entity order, borrowed for this call.
         * @param creator Authenticated local capability principal selected by the Prefab service.
         * @return Owner for spawn and later despawn, null to omit, or typed failure. No state is published here.
         */
        [[nodiscard]] virtual Result<std::shared_ptr<const Runtime::SceneGroupPublication>> Bind(
            const PreparedPrefabSpawn &recipe, const PrefabSpawnRequest &request, std::span<const Runtime::RuntimeComponentSet> projected,
            std::string_view creator) const = 0;
    };

    /** @brief Explicit host-owned inert codec for built-in cooked members.
     * @details Borrowed only synchronously on the Scene owner lane during bounded
     * preparation. The host outlives the spawn service; neither a queued
     * transaction nor a template lease retains this interface. Implementations
     * decode typed values, never resolve source files or select backends.
     */
    class PrefabComponentProjector {
    public:
        virtual ~PrefabComponentProjector() = default;
        /** @brief Projects one complete member through the canonical component codec.
         * @param source Immutable cooked occurrence and its portable payload.
         * @param destination Candidate entity components; unchanged on unsupported
         * type or failure.
         * @param primitiveMesh Candidate primitive geometry; unchanged on unsupported
         * type or failure.
         * @return True for one projected built-in, false for an unrecognized custom
         * type, or typed malformed/unsupported failure.
         * @throws std::bad_alloc When bounded candidate storage cannot be allocated;
         * no Scene state is published.
         */
        [[nodiscard]] virtual Result<bool> Project(const RawComponentPayload &source, Runtime::RuntimeComponentSet &destination,
                                                   std::optional<Runtime::PrimitiveMeshDescriptor> &primitiveMesh) const = 0;
    };

    namespace Detail {
        struct PrefabSpawnState;
        struct PrefabSpawnOperation;
        struct PrefabInstanceState;
    }  // namespace Detail

    /** @brief One generation-checked spawned entity and its portable authored identity. */
    struct PrefabSpawnedMember final {
        Runtime::EntityRef entity;
        CookedPrefabProvenance provenance;
    };

    /** @brief Read-only identity of one complete spawned group; never mutable Scene
     * storage. */
    class PrefabInstance final {
    public:
        PrefabInstance() = default;
        /** @brief Returns the generation-qualified root. @return Invalid for an empty
         * instance. */
        [[nodiscard]] Runtime::EntityRef Root() const noexcept;
        /** @brief Resolves one exact prefab-local address through the currently committed owning Scene.
         * @param address Stable cooked source address, including every enclosing nested occurrence.
         * @param scene Current owner-lane view of this group's Scene incarnation.
         * @return Owned entity/provenance or typed missing-address, wrong-scene or stale-generation failure.
         */
        [[nodiscard]] Result<PrefabSpawnedMember> ResolveMember(const PrefabObjectAddress &address,
                                                                const Runtime::RuntimeSceneView &scene) const;
        /** @brief Returns the actual durable occurrence for semantic persistence, even after this runtime cookie becomes stale.
         * @return Exact issued Save identity, or absence for an empty/ephemeral instance. Identity alone grants no mutation.
         */
        [[nodiscard]] std::optional<Runtime::SavePrefabInstanceId> PersistentId() const noexcept;

    private:
        friend class PrefabSpawnService;
        friend struct Detail::PrefabSpawnState;
        friend struct Detail::PrefabSpawnOperation;
        std::shared_ptr<const Detail::PrefabInstanceState> state_;
    };

    /** @brief Explicit copied binding to one declared external interface; separate
     * from initialization. */
    struct PrefabRuntimeBinding final {
        PrefabPropertyId id;
        Runtime::EntityRef target;
    };

    /** @brief Copied, bounded creation input. Placement is the root's local
     * transform relative to the optional parent. notBeforeTick addresses the first
     * eligible safe point, not asynchronous load completion. The operation expires
     * after 64 ticks beyond that point. Initialization IDs are runtime
     * declarations, never authoring paths/overrides.
     */
    struct PrefabSpawnRequest final {
        PrefabTemplateLoadRequest source;
        Math::Transform placement;
        std::optional<Runtime::EntityRef> parent;
        std::uint64_t notBeforeTick{1};
        std::vector<PrefabInitializationValue> initialization;
        std::vector<PrefabRuntimeBinding> bindings;
        std::optional<PrefabValueOverrideSet> overrides; /**< Complete canonical cooked-baseline deltas, separate from initialization. */
    };

    /** @brief Owner-lane observable operation states; only Cancel may run on
     * another thread. */
    enum class PrefabSpawnState {
        Pending,
        Committed,
        Failed,
        Cancelled
    };

    /** @brief Retainable operation observation with no service/Scene/provider
     * lifetime requirement. */
    class PrefabOperation final {
    public:
        PrefabOperation() = default;
        /** @brief Observes the last owner-lane completion. @return Failed for an
         * empty handle. */
        [[nodiscard]] PrefabSpawnState State() const noexcept;
        /** @brief Obtains the committed group for a spawn operation. @return Group or
         * original typed failure/not-ready. */
        [[nodiscard]] Result<PrefabInstance> Spawned() const;
        /** @brief Borrows the original typed operation error. @return Null for
         * pending/committed work. */
        [[nodiscard]] const Error *Failure() const noexcept;
        /** @brief Requests cancellation before publication; never blocks or joins
         * work. */
        void Cancel() const noexcept;

    private:
        friend struct Detail::PrefabSpawnState;
        std::shared_ptr<Detail::PrefabSpawnOperation> operation_;
    };

    /** @brief Explicit trusted module policy and unique Scene incarnation selected
     * by application composition. */
    struct GameplayPrefabBinding final {
        std::string moduleId;
        Runtime::SceneRuntimeId scene;
        bool enabled{};
        bool permissionGranted{};
        std::optional<std::vector<Gameplay::BehaviorTypeId>> behaviorAllowlist{};

        /**< Explicit registry-owned principals. Absent uses the module prefix;
         * present empty authorizes no behavior. */

        /** @brief Checks exact host-supplied registry principals, or the default
         * module namespace.
         * @param type Frozen registered behavior identity.
         * @return Whether this binding authorizes that behavior to receive a derived
         * capability.
         */
        [[nodiscard]] bool AdmitsBehavior(const Gameplay::BehaviorTypeId &type) const noexcept {
            if (behaviorAllowlist)
                return std::ranges::find(*behaviorAllowlist, type) != behaviorAllowlist->end();
            const auto &name = type.Value();
            return !moduleId.empty() && name.size() > moduleId.size() && name.starts_with(moduleId) && name[moduleId.size()] == '.';
        }
    };
}  // namespace Horo::Prefab

namespace Horo::Gameplay {
    /** @brief Copiable, explicitly granted cooked-prefab capability. It retains no
     * mutable Scene or provider. Requests run only on the service owner lane.
     * Revoke is an atomic fence safe on any thread; copied clients and pending
     * Scene transactions observe it. Destruction revokes the module scope before
     * owner teardown.
     */
    class GameplayPrefabContext final {
        /** @brief Construction authority retained only by the admitted service and
         * derived-client factory. */
        class ConstructionKey final {
            friend class GameplayPrefabContext;
            friend class Prefab::PrefabSpawnService;
            ConstructionKey() = default;
        };

    public:
        /** @brief Constructs an authorized client through shared allocation without
         * exposing construction authority.
         * @param key Private authority created only by the service or derived-client
         * factory.
         * @param state Retained service identity and revocable owner-lane state.
         * @param binding Trusted host policy, already admitted against this state.
         * @param scope Unique module scope identity.
         * @param parent Revocation ancestry for a derived client.
         * @param lineage Immutable Scene-owned inherited creation lineage.
         */
        GameplayPrefabContext(ConstructionKey key, std::shared_ptr<Prefab::Detail::PrefabSpawnState> state,
                              Prefab::GameplayPrefabBinding binding, std::uint64_t scope, CancellationToken parent = {},
                              std::vector<Assets::AssetId> lineage = {});
        ~GameplayPrefabContext();
        GameplayPrefabContext(const GameplayPrefabContext &) = delete;
        GameplayPrefabContext &operator=(const GameplayPrefabContext &) = delete;
        /** @brief Queues bounded cooked-template preparation and creation.
         * @param request Complete owned typed input.
         * @param cancellation External operation ancestry.
         * @return Observation handle or typed admission failure without accepted
         * work.
         */
        [[nodiscard]] Result<Prefab::PrefabOperation> Spawn(const Prefab::PrefabSpawnRequest &request,
                                                            const CancellationToken &cancellation = {}) const;
        /** @brief Queues retirement of a group created by this exact service and
         * module scope.
         * @param instance Committed group identity; arbitrary entities are not
         * accepted.
         * @param notBeforeTick First eligible safe point, bounded to 64 ticks ahead.
         * @param cancellation External operation ancestry.
         * @return Observation handle or typed rejection without mutation.
         */
        [[nodiscard]] Result<Prefab::PrefabOperation> Despawn(const Prefab::PrefabInstance &instance, std::uint64_t notBeforeTick,
                                                              const CancellationToken &cancellation = {}) const;
        /** @brief Acquires a fresh ordinary current-scope capability for a durable live occurrence owned by this module.
         * @param instance Durable occurrence identity. @return New generation-correct handle or typed revoked/foreign/tombstone failure.
         * @details Uses the same bounded Save inventory and actual current members; retained pre-Load handles remain stale.
         */
        [[nodiscard]] Result<Prefab::PrefabInstance> FindPersistent(Runtime::SavePrefabInstanceId instance) const;
        /** @brief Reads the admitted Scene owner's current fixed tick without
         * mutating or discovering services.
         * @return Exact owner tick (zero before simulation), or typed
         * revoked/wrong-lane/unavailable-Scene failure.
         * @details Owner-lane only. Callers schedule against this clock rather than a
         * module-local callback counter; use tick one for requests submitted before
         * the first simulation tick. The query performs no allocation on success.
         */
        [[nodiscard]] Result<std::uint64_t> CurrentTick() const;
        /** @brief Permanently closes this module grant before unload, failure or play
         * stop. */
        void Revoke() const noexcept;
        /** @brief Borrows immutable explicit routing. @return Exact host grant. */
        [[nodiscard]] const Prefab::GameplayPrefabBinding &Binding() const noexcept;
        /** @brief Resolves one declared reference interface from an existing
         * committed member.
         * @param owner Generation-qualified owning entity, never a mutable borrow.
         * @param member Exact existing member schema/occurrence.
         * @param property Cook-declared reference identity, separate from
         * initialization IDs.
         * @return Copied typed reference or typed
         * revoked/undeclared/unavailable-target failure. Optional absence is Unbound.
         */
        [[nodiscard]] Result<Runtime::RuntimeResolvedGroupReference> Reference(Runtime::EntityRef owner,
                                                                               const Runtime::RuntimeGroupMemberIdentity &member,
                                                                               Prefab::PrefabPropertyId property) const;

    private:
        friend class Prefab::PrefabSpawnService;
        friend class BehaviorRuntime;
        /** @brief Derives an instance client once at creation, preserving immutable
         * Scene-owned spawn lineage.
         * @param entity Exact committed attachment owner.
         * @return Child client or typed stale/lineage failure; neither module code
         * nor callbacks may reset lineage.
         */
        [[nodiscard]] Result<std::shared_ptr<const GameplayPrefabContext>> ForEntity(Runtime::EntityRef entity) const;
        std::shared_ptr<Prefab::Detail::PrefabSpawnState> state_;
        Prefab::GameplayPrefabBinding binding_;
        CancellationSource revocation_;
        std::uint64_t scope_{};
        std::vector<Assets::AssetId> lineage_;
    };
}  // namespace Horo::Gameplay

namespace Horo::Prefab {
    /** @brief Scene-owner-lane runtime operations over explicitly composed cooked
     * provider and Scene service. Borrowed authorities outlive this service. Hosts
     * advance it before Scene's lifecycle safe point, after updating the fixed
     * tick. One complete transaction is queued at a time. At most 32 pending and
     * 128 retained operations and 32 module scopes are admitted; no waiting, source
     * parsing, global discovery or behavior hooks occur here.
     */
    class PrefabSpawnService final : public Runtime::RuntimeLifecycleParticipant {
    public:
        /** @brief Captures one active Scene incarnation and frozen optional custom
         * component registry.
         * @param provider Verified runtime template authority, outliving this
         * service.
         * @param scenes Scene transaction authority, outliving this service.
         * @param components Frozen metadata authority for opaque custom components;
         * null rejects those members.
         * @param persistence Optional actual host Save identity owner; absence
         * retains ephemeral spawn behavior.
         * @param projector Explicit borrowed built-in codec, outliving this service;
         * null admits no built-in projection.
         */
        PrefabSpawnService(PrefabTemplateProvider &provider, Runtime::RuntimeSceneService &scenes,
                           const Gameplay::ComponentRegistry *components = nullptr, const PrefabComponentProjector *projector = nullptr,
                           std::shared_ptr<IPrefabPersistenceOwner> persistence = {},
                           std::shared_ptr<const PrefabValueSchemaSnapshot> schemas = {});
        /** @brief Prepares a Scene-owned service for one actual unpublished candidate, without starting or publishing it.
         * @param provider Existing host-owned verified template provider. @param scenes Existing canonical Scene service.
         * @param candidate Actual private candidate supplied by Scene preparation; it outlives this service through shutdown.
         * @param components Actual frozen component registry when used. @param projector Actual host built-in codec.
         * @param persistence Actual existing Save identity owner. @param schemas Explicit actual delta schemas.
         * @param initialTick Actual current host fixed-step cursor, not a saved/generated counter; commands retain existing bounded tick
         * policy.
         * @return Cold service; attachment binding may read this candidate, while ALL commands reject until actual publication.
         */
        [[nodiscard]] static Result<std::unique_ptr<PrefabSpawnService>> PrepareForScene(
            PrefabTemplateProvider &provider, Runtime::RuntimeSceneService &scenes, Runtime::RuntimeScene &candidate,
            const Gameplay::ComponentRegistry *components = nullptr, const PrefabComponentProjector *projector = nullptr,
            std::shared_ptr<IPrefabPersistenceOwner> persistence = {}, std::shared_ptr<const PrefabValueSchemaSnapshot> schemas = {},
            std::uint64_t initialTick = 0);
        ~PrefabSpawnService() override;
        PrefabSpawnService(const PrefabSpawnService &) = delete;
        PrefabSpawnService &operator=(const PrefabSpawnService &) = delete;
        /** @brief Installs the actual host Save identity owner once, before any accepted structural prefab queue.
         * @param persistence Existing activation's complete durable metadata owner; non-null and Scene-qualified by its preparation.
         * @return Success (including the identical already-installed owner), or typed late/foreign/closed rejection without mutation.
         * @details Pending unsubmitted loads are allowed so OnCreate requests are covered before their first safe-point commit.
         * Existing ephemeral groups are never assigned reconstructed IDs after publication.
         */
        [[nodiscard]] Result<void> InstallPersistenceOwner(std::shared_ptr<IPrefabPersistenceOwner> persistence);
        /**
         * @brief Installs an optional host publication owner for future cooked group transactions.
         * @param owner Explicit owner scoped to this service, retained until retirement.
         * @return Success or typed late, foreign, or closed rejection.
         * @pre No structural Prefab group has been submitted to this service.
         */
        [[nodiscard]] Result<void> InstallGroupPublicationOwner(std::shared_ptr<const IPrefabGroupPublicationOwner> owner);
        /** @brief Admits an explicitly permitted module to this exact active Scene.
         * @param binding Trusted host policy and routing; never inferred from a
         * service locator.
         * @return Revocable module capability or typed admission failure.
         * @details Const preserves service routing identity; admission mutates shared
         * owner-lane state and is not thread-safe.
         */
        [[nodiscard]] Result<std::shared_ptr<Gameplay::GameplayPrefabContext>> Acquire(GameplayPrefabBinding binding) const;
        /**
         * @brief Queues an admitted replica with its exact Scene publication owner.
         * @param request Verified local cooked source and resolved spawn intent.
         * @param publication One replica mapping owner, retained through later despawn.
         * @param cancellation Owning replica scope cancellation.
         * @return Operation receipt or typed admission failure.
         * @details Host-only submission uses the current safe-point cursor, including before the first fixed tick.
         */
        [[nodiscard]] Result<PrefabOperation> SpawnReplica(PrefabSpawnRequest request,
                                                           std::shared_ptr<const Runtime::SceneGroupPublication> publication,
                                                           const CancellationToken &cancellation) const;
        /**
         * @brief Retires an exact replica through its original group publication owner.
         * @param instance Group previously committed through SpawnReplica.
         * @param cancellation Owning replica scope cancellation.
         * @return Operation receipt or typed admission failure.
         */
        [[nodiscard]] Result<PrefabOperation> DespawnReplica(const PrefabInstance &instance, const CancellationToken &cancellation) const;
        /** @brief Advances bounded load/completion work and at most one eligible
         * Scene transaction.
         * @param tick Monotonic committed fixed tick; zero is allowed only before the
         * first simulation tick.
         * @return Owner-lane/tick failure; individual operations preserve their own
         * typed failure.
         * @details Const preserves service routing identity; the shared runtime state
         * and Scene queue may change.
         */
        [[nodiscard]] Result<void> Advance(std::uint64_t tick) const;
        /** @copydoc Runtime::RuntimeLifecycleParticipant::Startup */
        [[nodiscard]] Result<void> Startup(const CancellationToken &cancellation) override;
        /** @copydoc Runtime::RuntimeLifecycleParticipant::OnPhase */
        [[nodiscard]] Result<void> OnPhase(Runtime::RuntimePhase phase, const Runtime::FrameContext &context) override;
        /** @copydoc Runtime::RuntimeLifecycleParticipant::OnFixedUpdate */
        [[nodiscard]] Result<void> OnFixedUpdate(const Runtime::FixedStepContext &context) override;
        /** @brief Revokes pending publication and detaches borrowed authorities;
         * retained handles stay safe. */
        void Shutdown() noexcept override;

    private:
        std::shared_ptr<Detail::PrefabSpawnState> state_;
    };
}  // namespace Horo::Prefab
