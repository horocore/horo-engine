#pragma once

/**
 * @file RuntimeScene.h
 * @brief Generation-checked runtime scene ownership and deferred structural mutations.
 */

#include "Horo/Assets/AssetPayloadCache.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Runtime/RuntimeLifecycle.h"
#include "Horo/Runtime/Save/SaveReference.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"
#include "Horo/Vfx/VfxFrame.h"

#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <variant>
#include <vector>

namespace Horo::Assets {
    class AssetLoadService;
}

namespace Horo::Vfx {
    class VfxWorld;
}

namespace Horo::Runtime {
    class RuntimeScene;
    class RuntimeSceneView;
    class SceneRestoreCandidateCommands;
    class SceneCommandBuffer;
    class SceneStructuralCandidate;
    class SceneGroupPublication;
    class IStagedRestoreAggregatePublication;

    namespace Detail {
        class ActivatedSceneInstances;
        class StreamedSceneInstanceAccess;
        struct InitialActivatedSceneChildren;
    }  // namespace Detail

    /** @brief Exact durable member inventory for one private structural partition; entity is a dense command index. */
    struct SceneRestorePartitionMember final {
        std::size_t entity{};
        PersistentEntityId identity;
        std::uint64_t generation{};
    };

    /** @brief Save-owned qualified occurrence and complete live member inventory, never a runtime ownership grant. */
    struct SceneRestoreGroupPartition final {
        SaveWorldId world;
        SavePrefabInstanceId occurrence;
        std::size_t root{};
        std::vector<SceneRestorePartitionMember> members;
    };

    /** @brief Inert requested restore group budget; the actual Scene service clamps it to its host policy and hard caps.
     * Ordinary CreateGroup retains these existing default ceilings and uniform lineage.
     */
    struct SceneRestoreStructuralLimits final {
        std::size_t maximumEntities{256};
        std::size_t maximumResources{257};
        std::size_t maximumReferences{256};
        std::size_t maximumPhysicsReferences{4096};
        std::size_t maximumLineageEntries{4096};
        std::size_t maximumResourceBytes{std::numeric_limits<std::size_t>::max()};
    };

    /**
     * @brief Owned composite restore retained behind normal Scene preparation admission.
     * @details Preparation touches only the unpublished candidate. Pending readiness cannot activate
     *          the Scene. Commit reuses the original save operation cancellation gate and invokes the
     *          supplied no-fail Scene transfer before operation completion becomes observable.
     */
    class SceneAggregateRestore {
    public:
        virtual ~SceneAggregateRestore() = default;

        /** @brief Declares admitted Bundle/graph limits as inert metadata; the service applies lower host/hard ceilings.
         * @return Finite structural budget. Existing aggregates retain ordinary group limits.
         */
        [[nodiscard]] virtual SceneRestoreStructuralLimits StructuralLimits() const noexcept {
            return {};
        }

        /** @brief Validates declared partitions against the aggregate's sole admitted durable inventory.
         * @param partitions Complete live occurrence/member declarations; caller tokens confer no authority.
         * @return Typed mismatch/duplicate/absence failure or exact coverage. Default rejects nonempty declarations.
         */
        [[nodiscard]] virtual Result<void> ValidateRestorePartitions(std::span<const SceneRestoreGroupPartition> partitions) const;
        /** @brief Allocates exact identities and stages core values on the unpublished Scene.
         * @param scene Actual candidate owned by the Scene service, borrowed until retirement.
         * @return Success or a typed preparation failure with no active-state mutation. */
        [[nodiscard]] virtual Result<void> PrepareScene(RuntimeScene &scene) = 0;

        /** @brief Prepares the exact private candidate with an ephemeral service-owned command capability.
         * @param scene Actual unpublished candidate. @param commands Synchronous non-retainable command capability.
         * @return Original typed failure or successful preparation; publication remains with the aggregate gate.
         * @details Default forwards to the original overload so existing aggregates keep one preparation path.
         */
        [[nodiscard]] virtual Result<void> PrepareScene(RuntimeScene &scene, SceneRestoreCandidateCommands &commands) {
            (void)commands;
            return PrepareScene(scene);
        }

        /** @brief Advances bounded detached restore preparation at the owner lifecycle boundary.
         * @return Ready, still pending, or a typed failure requiring aggregate rollback. */
        [[nodiscard]] virtual Result<bool> PrepareOwners() = 0;
        /** @brief Revalidates current owner evidence immediately before the shared publication gate.
         * @param active Current active Scene view, or absence at initial load.
         * @return Success or typed stale/cancellation/reference failure before publication. */
        [[nodiscard]] virtual Result<void> ValidatePublication(const RuntimeSceneView *active) const = 0;
        /** @brief Publishes prepared roots through the original restore operation commit gate.
         * @param sceneTransfer Service-owned no-fail Scene aggregate transfer.
         * @return Success or a typed failure before any root has changed.
         * @pre Every Scene and restore candidate has passed publication validation.
         */
        [[nodiscard]] virtual Result<void> Commit(IStagedRestoreAggregatePublication &sceneTransfer) = 0;
        /** @brief Cancels and retires unpublished owned work without touching active state; repeated calls are harmless. */
        virtual void Rollback() noexcept = 0;
    };

    /** @brief Optional aggregate cleanup after actual old owner/Scene retirement, outside the publication gate.
     * @details Active aggregate ownership remains intact. Failed/pending transient retirement is retryable cleanup, never rollback.
     */
    class ISceneRestoreTransientRetirement {
    public:
        virtual ~ISceneRestoreTransientRetirement() = default;
        [[nodiscard]] virtual Result<bool> RetirePublishedTransient() = 0;
    };

    /** @brief Prepared-owner declaration of persistent dataset participation; runtime/backend world handles are not dataset IDs. */
    enum class SceneCanonicalDatasetProjection : std::uint8_t {
        Unqualified,
        Absent,
        PersistentWorld
    };
    /** @brief Finite admission bound for one aggregate Scene preparation. */
    inline constexpr std::size_t MaximumSceneActivationParticipants = 256;

    /** @brief Explicit host dependency order; placement producers finish before pose-dependent preparation. */
    enum class SceneActivationPhase : std::uint8_t {
        InitialPlacement,
        DerivedResources
    };
    /** @brief Host-only activation virtual contract revision; all host participants must rebuild together. */
    inline constexpr std::uint32_t SceneActivationParticipantContractVersion = 5;
    struct SceneInitialPlacement;

    /** @brief Detached subsystem state prepared for one aggregate runtime-scene candidate. */
    class SceneActivationCandidate {
    public:
        virtual ~SceneActivationCandidate() = default;
        /** @brief Revalidates authoritative evidence immediately before aggregate publication. */
        [[nodiscard]] virtual Result<void> ValidatePublication() const = 0;

        /** @brief Projects persistent dataset ownership from the actual prepared root, without activation or allocation.
         * @return Absent only when this owner contains no persistent dataset; legacy owners remain Unqualified.
         * @details PersistentWorld requires an actual typed dataset mapping before content-aware canonical capture is admitted.
         */
        [[nodiscard]] virtual SceneCanonicalDatasetProjection CanonicalDatasetProjection() const noexcept {
            return SceneCanonicalDatasetProjection::Unqualified;
        }

        /** @brief Borrows bounded immutable initial world poses from an InitialPlacement producer.
         * @return Empty for ordinary resource owners; storage remains owned by this candidate through preparation.
         * @details Scene validates exact owner identity, uniqueness and representable parent-relative TRS before
         * applying all facts to its private candidate. No source document or active Scene is changed.
         */
        [[nodiscard]] virtual std::span<const SceneInitialPlacement> InitialPlacements() const noexcept {
            return {};
        }

        /** @brief Installs fully validated state after every aggregate participant has passed validation.
         * @details Implementations must not fail, allocate, or perform provider work in this call. */
        virtual void Publish() noexcept {
            // Validation-only participants own no state to install at the aggregate publication boundary.
        }

        /** @brief Closes subsystem admission and releases fully prepared state; safe before or after publication. */
        virtual void Shutdown() noexcept = 0;
    };

    /** @brief Owned pure admission predicate retained until deferred scene publication or cancellation. */
    class ScenePublicationCheck {
    public:
        virtual ~ScenePublicationCheck() = default;
        /** @brief Revalidates external owner evidence at the publication safe point.
         * @return Success or a typed rejection that preserves the active scene.
         * @details Must not mutate state, allocate resources or perform I/O. Referenced authorities must outlive the pending operation.
         */
        [[nodiscard]] virtual Result<void> ValidatePublication() const = 0;

        /** @brief Revalidates the actual prepared aggregate's sealed canonical dataset projection before publication.
         * @param projection Projection gathered by Scene from the actual prepared roots at load time.
         * @return Success or typed unsupported composition; ordinary legacy predicates retain their existing behavior.
         */
        [[nodiscard]] virtual Result<void> ValidatePreparedComposition(SceneCanonicalDatasetProjection projection) const {
            (void)projection;
            return Result<void>::Success();
        }
    };

    /** @brief Immutable integration-owned identity evidence retained with a published independent baseline.
     * @details Contains only identity values. This seam preserves owning-module identity types without a reverse
     * dependency from Scene into that integration. Readiness authorities and cancellation stay in publication checks.
     */
    class SceneBaselineOwnership {
    public:
        virtual ~SceneBaselineOwnership() = default;
        /** @brief Compares exact durable owner namespace and incarnation without callbacks or allocation.
         * @param other Proposed replacement/retirement owner evidence.
         * @return True only for the same typed owner; foreign evidence types must return false.
         */
        [[nodiscard]] virtual bool Matches(const SceneBaselineOwnership &other) const noexcept = 0;

        /** @brief Compares the exact pending operation incarnation, including content revision and attempt generation.
         * @param other Captured cancellation evidence. @return True only for the same operation; default denies cancellation.
         */
        [[nodiscard]] virtual bool MatchesOperation(const SceneBaselineOwnership &other) const noexcept {
            (void)other;
            return false;
        }
    };

    struct RuntimeSceneAssetView;

    /** @brief Closed typed owner requirements for newly supported Scene activation capabilities. */
    enum class SceneActivationOwner : std::uint8_t {
        Animation
    };

    /** @brief Host-injected subsystem participating in aggregate runtime-scene publication. */
    class SceneActivationParticipant {
    public:
        virtual ~SceneActivationParticipant() = default;

        /** @brief Discovers bounded portable dependency roles from one exact already-loaded asset.
         * @param asset Invocation-scoped loaded HCAF bytes and actual pinned registry identity/type; never retain the view.
         * @param cancellation Exact current owner callback cancellation; never retain a context reference.
         * @param maximumReturnedDependencies Remaining whole-preparation charged-reference budget, including duplicates.
         * @return Complete bounded declarations or typed failure; default legacy participants declare none.
         * @details Cold owner lane only. No I/O, loads, actor activation, cache/publication or retained Scene borrow.
         * The Scene service validates/merges into its existing snapshot/load group and inspects each asset once per participant.
         */
        [[nodiscard]] virtual Result<std::vector<SceneAssetDependency>> DiscoverDependencies(const RuntimeSceneAssetView &asset,
                                                                                             const CancellationToken &cancellation,
                                                                                             std::size_t maximumReturnedDependencies) {
            (void)asset;
            (void)cancellation;
            (void)maximumReturnedDependencies;
            return Result<std::vector<SceneAssetDependency>>::Success({});
        }

        /** @brief Declares one actual composed owner; legacy participants do not claim new capabilities.
         * @return Animation only for the canonical Animation-owned activation adapter, otherwise absent.
         */
        [[nodiscard]] virtual std::optional<SceneActivationOwner> RequiredOwner() const noexcept {
            return std::nullopt;
        }

        /** @brief Declares preparation dependency without backend discovery or incidental registration ordering.
         * @return InitialPlacement only for owners projecting recovered initial poses; all other owners derive resources afterward.
         */
        [[nodiscard]] virtual SceneActivationPhase PreparationPhase() const noexcept {
            return SceneActivationPhase::DerivedResources;
        }

        /** @brief Prepares scene-owned subsystem storage before immutable activation validation.
         * @param scene Exact unpublished candidate whose identity the host uses for preparation.
         * @return Success or typed preparation failure; the service destroys the entire candidate on failure.
         * @details This hook runs within the declared phase before that phase's immutable Prepare calls.
         * Derived owners, including VFX adapters, observe finalized initial placement and may attach admitted VFX state here. No active
         * Scene, publication callback, service registration or backend selection is allowed. Existing participants require no mutable
         * preparation.
         */
        [[nodiscard]] virtual Result<void> PrepareOwnedScene(RuntimeScene &scene) {
            (void)scene;
            return Result<void>::Success();
        }

        /** @brief Prepares and fully finalizes detached subsystem state for an unpublished scene candidate.
         * @param definition Validated immutable scene definition.
         * @param scene Borrowed unpublished scene candidate.
         * @return Owned candidate ready for evidence validation and no-fail aggregate publication, or a typed error.
         */
        [[nodiscard]] virtual Result<std::unique_ptr<SceneActivationCandidate>> Prepare(const RuntimeSceneDefinition &definition,
                                                                                        const RuntimeSceneView &scene) = 0;

        /** @brief Prepares optional detached owner state for normal unload of the exact active Scene.
         * @param scene Borrowed active generation; implementations must retain their own immutable leases, never component pointers.
         * @return An optional owned candidate, or the original typed failure preserving all active roots.
         * @details The service prepares and validates every retirement candidate before any publication. A null candidate opts out.
         * Publish must remove only this Scene's ownership without allocation or failure. Candidate Shutdown abandons unpublished
         * work or releases an already published transaction. Forced service shutdown skips this fallible hook: the active
         * activation candidate's Shutdown must revoke its scope and retain/drain outstanding leases independently.
         */
        [[nodiscard]] virtual Result<std::unique_ptr<SceneActivationCandidate>> PrepareRetirement(const RuntimeSceneView &scene);
    };

    namespace ScenePublicationDetail {
        struct State;
    }
    /** @brief Terminal disposition of the exact Scene-owned queue operation. */
    enum class ScenePublicationStatus : std::uint8_t {
        Pending,
        Published,
        Rejected,
        Cancelled
    };

    /** @brief Value-only observation; only a published receipt has a nonzero scene and revision. */
    struct ScenePublicationSnapshot final {
        ScenePublicationStatus status{ScenePublicationStatus::Pending};
        SceneRuntimeId scene;
        std::uint64_t structuralRevision{};
        SceneCanonicalDatasetProjection datasets{SceneCanonicalDatasetProjection::Unqualified};
    };

    /** @brief Retained observer issued only by actual Scene queue admission, never a caller-provided identity assertion.
     * @details All access occurs on the queue owner thread. The observer retains no SceneView and survives service retirement.
     */
    class ScenePublicationReceipt final {
    public:
        ScenePublicationReceipt(const ScenePublicationReceipt &) noexcept = default;
        ScenePublicationReceipt &operator=(const ScenePublicationReceipt &) noexcept = default;
        ScenePublicationReceipt(ScenePublicationReceipt &&) noexcept = default;
        ScenePublicationReceipt &operator=(ScenePublicationReceipt &&) noexcept = default;
        /** @brief Observes the exact admitted operation on its owner thread.
         * @return Pending/terminal evidence, or typed wrong-thread/moved/ordinary queue error. Published identities are Scene-issued.
         */
        [[nodiscard]] Result<ScenePublicationSnapshot> Snapshot() const;

    private:
        friend class RuntimeSceneService;
        friend class Detail::ActivatedSceneInstances;

        explicit ScenePublicationReceipt(std::shared_ptr<ScenePublicationDetail::State> state) noexcept : state_(std::move(state)) {}

        std::shared_ptr<ScenePublicationDetail::State> state_;
    };

    /** @brief Generation-checked entity slot identity within one runtime scene. */
    struct EntityId {
        std::uint32_t index{};
        std::uint32_t generation{};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return generation != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const EntityId &) const noexcept = default;
    };

    /** @brief Complete runtime entity reference including its owning scene domain. */
    struct EntityRef {
        SceneRuntimeId runtime;
        EntityId entity;

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return runtime.IsValid() && entity.IsValid();
        }

        [[nodiscard]] constexpr auto operator<=>(const EntityRef &) const noexcept = default;
    };

    /** @brief Exact candidate entity and authoritative collision-root world pose, with no mutable Scene borrow. */
    struct SceneInitialPlacement final {
        EntityRef owner;
        Math::Vec3 position;
        Math::Quaternion heading;
    };

    /** @brief Testable generation-retirement policy; production uses the uint32 maximum. */
    struct RuntimeSceneConfig {
        std::uint32_t maximumGeneration{std::numeric_limits<std::uint32_t>::max()};
    };

    /** @brief Bounded asset preparation limits for one runtime scene candidate. */
    struct RuntimeSceneAssetLimits {
        std::size_t maximumDependencies{1024};                         /**< Maximum required assets in one definition. */
        std::size_t maximumConcurrentLoads{8};                         /**< Maximum in-flight provider requests. */
        std::size_t maximumResidentBytes{1024ULL * 1024ULL * 1024ULL}; /**< Per-candidate logical byte budget. */
        std::size_t maximumDependencyReferences{
            65536}; /**< Whole discovered-edge work budget, including duplicates; hard ceiling 1048576. */
    };

    /** @brief Allocation-free borrowed cooked payload resolved for an active scene. */
    struct RuntimeSceneAssetView {
        Assets::AssetId id;                  /**< Stable identity of the resolved payload. */
        const Assets::AssetTypeId *type{};   /**< Borrowed validated type owned by the scene. */
        std::span<const std::uint8_t> bytes; /**< Borrowed immutable cooked bytes. */
    };

    /** @brief Exact named cooked envelope retained by every live entity in a structural group.
     * @details Owners validate the envelope against metadata before realization; the lease pins immutable cooked resource bytes,
     * not a source path or a mutable catalog lookup. Group retirement releases pins only after native owner retirement.
     */
    struct RuntimeGroupAssetLease final {
        Assets::AssetDependency metadata;
        Assets::AssetPayloadLease artifact;
    };

    /** @brief Complete initial topology and component state for a deferred runtime create. */
    struct RuntimeEntityCreateInfo {
        Math::Transform localTransform;
        std::optional<EntityRef> parent;
        std::optional<SceneObjectId> authoredObject;
        std::optional<PrimitiveMeshDescriptor> primitiveMesh;
        RuntimeComponentSet components;
    };

    /** @brief Typed Physics producer field receiving an exact runtime body reference after group reservation. */
    enum class GroupPhysicsReferenceKind {
        ColliderBody,
        ConstraintFirst,
        ConstraintSecond
    };

    /** @brief Dense group-local entity address, never an authored object ID or published runtime handle. */
    struct RuntimeGroupEntitySlot final {
        std::size_t index{};
    };

    /** @brief Exact existing member schema/occurrence inside one immutable runtime group. */
    struct RuntimeGroupMemberIdentity final {
        std::variant<Gameplay::ComponentTypeId, Gameplay::BehaviorTypeId> type;
        std::uint64_t instance{};
        [[nodiscard]] bool operator==(const RuntimeGroupMemberIdentity &) const noexcept = default;
    };

    /** @brief A dense target member resolved after every group entity has been reserved. */
    struct RuntimeGroupMemberSlot final {
        RuntimeGroupEntitySlot entity;
        std::size_t member{};
    };

    /** @brief Exact generation-qualified external relationship with optional component compatibility. */
    struct RuntimeGroupExternalReference final {
        EntityRef entity;
        std::optional<Gameplay::ComponentTypeId> component;
    };

    /** @brief External binding to an entity in the same complete private group reservation.
     * @details Command input only. Resolves to RuntimeGroupExternalReference after all slots are reserved,
     * preserving the published external category for forward/cyclic bindings. No live EntityRef is fabricated.
     */
    struct RuntimeGroupExternalEntitySlot final {
        RuntimeGroupEntitySlot entity;
        std::optional<Gameplay::ComponentTypeId> component;
    };

    /** @brief One cook-owned typed reference interface; an absent optional binding is explicit Unbound. */
    struct RuntimeGroupReference final {
        std::size_t ownerMember{};
        std::uint64_t property{};
        std::variant<std::monostate, RuntimeGroupEntitySlot, RuntimeGroupMemberSlot, Assets::AssetDependency, RuntimeGroupExternalReference,
                     RuntimeGroupExternalEntitySlot>
            target;
    };

    /** @brief Published typed member relationship. No ECS addresses or mutable component borrows are exposed. */
    struct RuntimeGroupMemberReference final {
        EntityRef entity;
        RuntimeGroupMemberIdentity member;
    };

    /** @brief Scene-owned immutable generation-qualified reference available only after complete publication. */
    struct RuntimeResolvedGroupReference final {
        RuntimeGroupMemberIdentity owner;
        std::uint64_t property{};
        std::variant<std::monostate, EntityRef, RuntimeGroupMemberReference, Assets::AssetDependency, RuntimeGroupExternalReference> target;
    };

    /** @brief One complete typed Physics reference fixup.
     * External targets must be live in the receiving committed Scene before this command buffer
     * and remain live in its final candidate. Group-local slots may refer forward within the group.
     */
    struct GroupPhysicsBodyReference final {
        GroupPhysicsReferenceKind kind;
        std::size_t component{}; /**< Collider/constraint occurrence in this entity's typed component array. */
        std::variant<RuntimeGroupEntitySlot, EntityRef> target;
        PhysicsBodySlotId body; /**< Exact body slot on the target; never selected by hierarchy or display name. */
    };

    /** @brief Scene-owned generation-qualified result of a typed group reference fixup. */
    struct ResolvedGroupPhysicsBodyReference final {
        GroupPhysicsReferenceKind kind;
        std::size_t component{};
        EntityRef target;
        PhysicsBodySlotId body;
    };

    /** @brief One complete projected entity in a parent-before-child structural group. */
    struct RuntimeEntityGroupEntry final {
        RuntimeEntityCreateInfo info;
        std::optional<std::size_t> parentInGroup;                 /**< Earlier group index; mutually exclusive with info.parent. */
        std::vector<GroupPhysicsBodyReference> physicsReferences; /**< Resolved only after the complete group is reserved. */
        std::vector<RuntimeGroupMemberIdentity> members;          /**< Complete cook-projected occurrence metadata. */
        std::vector<RuntimeGroupReference> references; /**< Declared reference interfaces, separate from initialization values. */
        std::vector<Assets::AssetId> spawnLineage;     /**< Bounded immutable inherited creation evidence, at most 16 unique assets. */
        std::optional<std::size_t> restorePartition;   /**< Private restore command partition; ordinary CreateGroup rejects it. */
    };

    /** @brief Generation, catalog and cancellation evidence rechecked by Scene at structural publication. */
    struct SceneStructuralAdmission final {
        SceneRuntimeId scene;
        Assets::AssetRegistryRevision registry;
        CancellationToken cancellation;
        CancellationToken ownerCancellation; /**< Host owner retirement closes pending publication without callbacks. */
        CancellationToken scopeCancellation; /**< Module/capability revocation closes copied clients and queued work. */
    };

    /** @brief Stable token resolved to an EntityRef only after a successful structural commit. */
    struct DeferredEntity {
        std::uint64_t value{};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return value != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const DeferredEntity &) const noexcept = default;
    };

    /** @brief One deferred-create resolution emitted by a successful structural commit. */
    struct DeferredEntityResolution {
        DeferredEntity deferred;
        EntityRef entity;
    };

    /** @brief Atomic result of one committed structural command batch. */
    struct StructuralCommitResult {
        std::vector<DeferredEntityResolution> created;
        std::size_t destroyed{};
        std::size_t transformsUpdated{};
        std::size_t baselinesAttached{}; /**< Complete attached or replaced ownership records. */
        std::size_t baselinesDetached{}; /**< Complete explicitly retired ownership records. */
    };

    /** @brief Service-issued ephemeral mutation capability for one exact unpublished restore candidate.
     * @details Borrowed only during PrepareScene. Never retain a reference/pointer or invoke after that call.
     * Cannot be copied, moved, constructed or selected by domain callers. Uses the issuing service's actual
     * registry and the normal Scene structural admission checks; it publishes no active state.
     */
    class SceneRestoreCandidateCommands {
        friend class RuntimeSceneService;
        SceneRestoreCandidateCommands() = default;

    public:
        virtual ~SceneRestoreCandidateCommands() = default;
        SceneRestoreCandidateCommands(const SceneRestoreCandidateCommands &) = delete;
        SceneRestoreCandidateCommands &operator=(const SceneRestoreCandidateCommands &) = delete;
        /** @brief Commits one complete command batch to the exact private candidate on its owner lane.
         * @param commands Complete bounded batch. @return Actual structural receipt data or original typed error.
         */
        [[nodiscard]] virtual Result<StructuralCommitResult> Commit(const SceneCommandBuffer &commands) = 0;
        /** @brief Builds one complete restore group with actual candidate admission and service-clamped Bundle/host bounds.
         * @param commands Receiving unsubmitted buffer. @param entries Complete exact prepared projection.
         * @param resources Actual immutable named leases. @param cancellation Original restore ancestry.
         * @return Dense deferred tokens or original typed budget/admission failure; no Scene mutation.
         */
        [[nodiscard]] virtual Result<std::vector<DeferredEntity>> CreateGroup(SceneCommandBuffer &commands,
                                                                              std::vector<RuntimeEntityGroupEntry> entries,
                                                                              std::vector<RuntimeGroupAssetLease> resources,
                                                                              const CancellationToken &cancellation,
                                                                              std::vector<SceneRestoreGroupPartition> partitions) = 0;
    };

    /** @brief Explicit aggregate ceilings for independent baselines attached to one canonical scene. */
    struct SceneBaselineAttachmentLimits final {
        std::size_t maximumAttachments{}; /**< Positive resident baseline ceiling. */
        std::size_t maximumEntities{};    /**< Positive aggregate attached entity ceiling. */
        std::size_t maximumResources{};   /**< Positive aggregate named resource pin ceiling. */
    };

    /** @brief Borrowed published ownership of one independent baseline in the canonical runtime domain. */
    struct SceneBaselineAttachmentView final {
        SceneDefinitionId id;
        SceneDefinitionRevision revision;
        std::span<const EntityId> entities;                /**< Generation-qualified slots owned by this baseline. */
        std::span<const RuntimeGroupAssetLease> resources; /**< Exact shared immutable closure, including empty baselines. */
        const SceneBaselineOwnership *ownership{};         /**< Immutable identity borrow; invalidated with this view. */
    };

    /** @brief Immutable observation of one Scene-owned transaction, retained safely through Scene/service retirement.
     * Observers use the Scene owner lane. Pending means unpublished. A committed receipt is visible to post-publication
     * callbacks and remains successful after entity retirement.
     */
    class SceneStructuralReceipt final {
    public:
        /** @brief Reports whether the transaction has completed. @return True for committed or rejected work. */
        [[nodiscard]] bool Complete() const noexcept {
            return result_.has_value() || error_.has_value();
        }

        /** @brief Borrows the exact committed result. @return Null while pending or rejected. */
        [[nodiscard]] const StructuralCommitResult *ResultValue() const noexcept {
            return result_ ? &*result_ : nullptr;
        }

        /** @brief Borrows the original typed rejection. @return Null while pending or committed. */
        [[nodiscard]] const Error *Failure() const noexcept {
            return error_ ? &*error_ : nullptr;
        }

    private:
        friend class RuntimeSceneService;
        std::optional<StructuralCommitResult> result_;
        std::optional<Error> error_;
    };

    /** @brief Owner-thread command buffer for structural changes at the lifecycle safe point. */
    class SceneCommandBuffer final {
    public:
        /** @brief Queues an entity with its complete initial component topology. @param createInfo Complete initial state
         * copied into the command. @return Batch-local deferred token. */
        [[nodiscard]] DeferredEntity Create(RuntimeEntityCreateInfo createInfo);
        /** @brief Queues a complete bounded group atomically, retaining exact verified resource allocations.
         * @param entries Nonempty parent-before-child complete runtime projections, at most 256 entities.
         * @param resources Canonical artifact pins required by the group, at most 257 nonempty leases.
         * @param admission Exact scene/catalog/cancellation evidence required at the safe point.
         * @return Deferred tokens or a typed rejection without changing this buffer.
         */
        [[nodiscard]] Result<std::vector<DeferredEntity>> CreateGroup(std::vector<RuntimeEntityGroupEntry> entries,
                                                                      std::vector<RuntimeGroupAssetLease> resources,
                                                                      const SceneStructuralAdmission &admission);
        /** @brief Queues retirement of an exact complete resource group in reverse topology order.
         * @param entities Original parent-before-child generation-qualified group identities.
         * @param admission Scene and cancellation evidence rechecked before publication. Retirement uses retained resource
         * ownership and does not require the creation catalog revision to remain current.
         * @return Success or rejection without queued work. Missing/reused entities and foreign children fail atomically.
         */
        [[nodiscard]] Result<void> DestroyGroup(std::vector<EntityRef> entities, const SceneStructuralAdmission &admission);
        /**
         * @brief Associates an external owner with one exact ordinary group creation or destruction.
         * @param publication Owner retained through commit or rollback.
         * @return Success for a buffer containing exactly one group, or a typed rejection.
         * @pre A bound buffer must remain a single ordinary group until it is committed.
         */
        [[nodiscard]] Result<void> BindGroupPublication(std::shared_ptr<const SceneGroupPublication> publication);
        /** @brief Binds one optional feature owner to a single attach or detach transaction.
         * @param publication Owner of the exact cell feature preparation.
         * @return Success or typed rejection, preserving the command buffer on failure.
         */
        [[nodiscard]] Result<void> BindBaselinePublication(std::shared_ptr<const SceneGroupPublication> publication);
        /** @brief Queues an independent baseline or an exact revision replacement in the receiving scene.
         * @param definition Owned validated flattened input; authored IDs must be unique in the final scene.
         * @param resources Complete exact named dependency closure, already prepared by the asset owner.
         * @param admission Exact scene, registry and cancellation evidence rechecked before publication.
         * @param limits Positive aggregate resident ceilings, including empty baselines.
         * @param expectedRevision Zero requires absence; otherwise names the exact baseline replaced by a newer revision.
         * @param publicationCheck Non-null pure owner predicate retained through rollback or publication.
         * @param ownership Non-null immutable owner namespace/incarnation evidence retained by the published record.
         * @return Typed admission result without modifying this buffer on failure.
         * @details Safe-point commit transfers every entity, hierarchy, resource pin and ownership record atomically.
         */
        [[nodiscard]] Result<void> AttachBaseline(RuntimeSceneDefinition definition, std::vector<RuntimeGroupAssetLease> resources,
                                                  const SceneStructuralAdmission &admission, SceneBaselineAttachmentLimits limits,
                                                  SceneDefinitionRevision expectedRevision,
                                                  std::shared_ptr<const ScenePublicationCheck> publicationCheck,
                                                  std::shared_ptr<const SceneBaselineOwnership> ownership);
        /** @brief Queues exact baseline retirement; unrelated resident slots remain unchanged.
         * @param id Stable baseline Scene identity. @param revision Exact committed source revision.
         * @param admission Current scene/catalog/cancellation fence. @param publicationCheck Retained owner predicate.
         * @param ownership Exact immutable owner namespace/incarnation evidence.
         * @return Typed admission result; deferred errors preserve the complete active baseline.
         */
        [[nodiscard]] Result<void> DetachBaseline(SceneDefinitionId id, SceneDefinitionRevision revision,
                                                  const SceneStructuralAdmission &admission,
                                                  std::shared_ptr<const ScenePublicationCheck> publicationCheck,
                                                  std::shared_ptr<const SceneBaselineOwnership> ownership);
        /** @brief Queues destruction of an existing generation-checked entity. @param entity Reference validated when the
         * batch commits. */
        void Destroy(EntityRef entity);
        /** @brief Queues a local-transform replacement validated when the batch commits. */
        void SetLocalTransform(EntityRef entity, Math::Transform localTransform);
        /** @brief Queues a transform with exact Scene and cancellation admission checked before final publication.
         * @param entity Exact receiving entity generation.
         * @param localTransform Complete replacement copied into the command.
         * @param admission Scene and cancellation evidence; transform updates do not depend on an asset registry revision.
         */
        void SetLocalTransform(EntityRef entity, Math::Transform localTransform, const SceneStructuralAdmission &admission);
        /** @brief Reports whether no structural commands are queued. @return True when the buffer has no commands. */
        [[nodiscard]] bool Empty() const noexcept;

    private:
        friend class RuntimeScene;
        friend class RuntimeSceneService;

        /** @brief Private policy selectable only by the normal wrapper or actual service-issued restore capability. */
        struct GroupPolicy final {
            SceneRestoreStructuralLimits limits;
            bool uniformLineage{true};
        };

        /** @brief Same canonical group validator/builder for ordinary and explicitly bounded private restore admission. */
        [[nodiscard]] Result<std::vector<DeferredEntity>> CreateGroupInternal(std::vector<RuntimeEntityGroupEntry> entries,
                                                                              std::vector<RuntimeGroupAssetLease> resources,
                                                                              const SceneStructuralAdmission &admission,
                                                                              const GroupPolicy &policy,
                                                                              std::vector<SceneRestoreGroupPartition> partitions);

        /** @brief Identifies service-sealed restore commands, including revoked copies, for ordinary-path rejection. */
        [[nodiscard]] bool HasRestoreGroups() const noexcept;

        struct CreateCommand {
            DeferredEntity deferred;
            RuntimeEntityCreateInfo info;
        };

        struct DestroyCommand {
            EntityRef entity;
        };

        struct SetLocalTransformCommand {
            EntityRef entity;
            Math::Transform localTransform;
            std::optional<SceneStructuralAdmission> admission;
        };

        /** @brief Private retained control minted only for one synchronous service capability; command copies cannot renew it. */
        struct RestoreGroupSeal final {
            bool valid{true};
        };

        struct CreateGroupCommand {
            std::vector<RuntimeEntityGroupEntry> entries;
            std::vector<RuntimeGroupAssetLease> resources;
            std::vector<DeferredEntity> deferred;
            SceneStructuralAdmission admission;
            bool uniformLineage{true};
            std::vector<SceneRestoreGroupPartition> partitions;
            std::shared_ptr<const RestoreGroupSeal> restoreSeal{};
        };

        struct DestroyGroupCommand {
            std::vector<EntityRef> entities;
            SceneStructuralAdmission admission;
        };

        struct AttachBaselineCommand {
            RuntimeSceneDefinition definition;
            std::vector<RuntimeGroupAssetLease> resources;
            SceneStructuralAdmission admission;
            SceneBaselineAttachmentLimits limits;
            SceneDefinitionRevision expectedRevision;
            std::shared_ptr<const ScenePublicationCheck> publicationCheck;
            std::shared_ptr<const SceneBaselineOwnership> ownership;
        };

        struct DetachBaselineCommand {
            SceneDefinitionId id;
            SceneDefinitionRevision revision;
            SceneStructuralAdmission admission;
            std::shared_ptr<const ScenePublicationCheck> publicationCheck;
            std::shared_ptr<const SceneBaselineOwnership> ownership;
        };

        using Command = std::variant<CreateCommand, DestroyCommand, SetLocalTransformCommand, CreateGroupCommand, DestroyGroupCommand,
                                     AttachBaselineCommand, DetachBaselineCommand>;
        [[nodiscard]] Result<void> ValidateAdmission(SceneRuntimeId scene, Assets::AssetRegistryRevision registry) const;
        [[nodiscard]] bool HasSingleOrdinaryGroup() const noexcept;
        [[nodiscard]] bool HasSingleBaseline() const noexcept;
        [[nodiscard]] Result<void> ValidateBaselineResources(const Assets::AssetRegistry *registry) const;
        std::vector<Command> commands_;
        std::shared_ptr<const SceneGroupPublication> groupPublication_;
        std::uint64_t nextDeferred_{1};
    };

    /** @brief Allocation-free value view of one active runtime entity slot. */
    struct RuntimeEntityView {
        EntityRef entity;
        std::optional<SceneObjectId> authoredObject;
        std::optional<EntityRef> parent;
        const Math::Transform *localTransform{};
        const std::optional<PrimitiveMeshDescriptor> *primitiveMesh{};
        const RuntimeComponentSet *components{};
        std::span<const ResolvedGroupPhysicsBodyReference> physicsReferences; /**< Runtime binding authority, not durable authoring. */
        std::span<const RuntimeGroupAssetLease> groupAssets;            /**< Exact named envelope pins, borrowed for this entity view. */
        std::span<const RuntimeResolvedGroupReference> groupReferences; /**< Borrowed immutable post-publication reference interfaces. */
        std::span<const Assets::AssetId> groupSpawnLineage; /**< Borrowed inherited creation evidence for host capability scoping. */
        const Math::Transform
            *replicaPresentationTransform{}; /**< Optional committed replica pose, separate from the simulation transform. */

        /** @brief Returns the effective local pose for presentation, with the ordinary Scene pose as its baseline. */
        [[nodiscard]] const Math::Transform *PresentationLocalTransform() const noexcept {
            return replicaPresentationTransform ? replicaPresentationTransform : localTransform;
        }
    };

    /** @brief Explicit subsystem ownership for staged structural changes; never backend discovery. */
    enum class SceneStructuralOwner {
        Physics,
        Gameplay,
        AI,
        Animation,
        Navigation
    };

    /** @brief Explicit structural preparation order, independent of host registration order. */
    enum class SceneStructuralPreparationPhase {
        Identity,
        DerivedResources
    };

    /** @brief AI-owned identity reservation for one new verified prefab entity in the private candidate. */
    struct SceneAgentIdentityProjection final {
        EntityRef entity;
        AI::AgentId original;
        AI::AgentId resolved;
    };

    /** @brief Unpublished subsystem additions/removals owned until aggregate commit or rollback. */
    class SceneStructuralCandidate {
    public:
        virtual ~SceneStructuralCandidate() = default;

        /** @brief Borrows complete identity facts until candidate destruction; only the AI identity producer may return facts.
         * @return Empty for existing derived owners. Scene validates the complete set before dependent preparation. */
        [[nodiscard]] virtual std::span<const SceneAgentIdentityProjection> AgentIdentities() const noexcept {
            return {};
        }

        /** @brief Rechecks exact owner generations after every candidate has prepared. @return Typed failure without publication. */
        [[nodiscard]] virtual Result<void> ValidatePublication() const = 0;
        /** @brief Publishes fully reserved owner state at the drained lifecycle safe point; no callbacks/allocation/failure. */
        virtual void Publish() noexcept = 0;
        /** @brief Runs owner lifecycle notifications only after every owner and Scene is visible.
         * @details Behavior construction/hook faults are reported, never structural rollback after publication.
         * @return Notification result; failure leaves the already committed structural result available.
         */
        [[nodiscard]] virtual Result<void> AfterPublication() = 0;
    };

    /** @brief Optional command-scoped owner of state published with one complete Scene group. */
    class SceneGroupPublication {
    public:
        virtual ~SceneGroupPublication() = default;
        /**
         * @brief Prepares additional owner state using the complete group in its original member order.
         * @param active Existing committed Scene, borrowed only for this call.
         * @param members Exact reserved identities for creation or the exact live identities for retirement.
         * @param creating True for creation and false for retirement.
         * @return Unpublished owner state, or a typed error rolling back the complete group.
         * @details Runs after reference fixups and ordinary owner preparation. It cannot mutate live Scene or other owners.
         */
        [[nodiscard]] virtual Result<std::unique_ptr<SceneStructuralCandidate>> Prepare(const RuntimeSceneView &active,
                                                                                        std::span<const EntityRef> members,
                                                                                        bool creating) const = 0;
    };

    /** @brief Borrowed exact baseline inputs retained by one structural command batch; never stored by a participant. */
    struct SceneBaselinePreparationView final {
        const RuntimeSceneDefinition &definition;
        std::span<const RuntimeGroupAssetLease> resources;
    };

    /** @brief Borrowed read access to the detached hierarchy during one structural preparation call. */
    struct SceneStructuralHierarchyView final {
        const void *context{};
        std::optional<RuntimeEntityView> (*find)(const void *, EntityRef){};

        [[nodiscard]] std::optional<RuntimeEntityView> Find(EntityRef entity) const {
            return find ? find(context, entity) : std::nullopt;
        }
    };

    /** @brief Host structural-participant virtual contract revision; external host implementations must rebuild. */
    inline constexpr std::uint32_t SceneStructuralParticipantContractVersion = 6;

    /** @brief Application-composed subsystem participant for bounded Scene group transactions. */
    class SceneStructuralParticipant {
    public:
        virtual ~SceneStructuralParticipant() = default;

        /** @brief Declares preparation authority. Exactly one AI owner may produce identities; existing owners remain derived.
         * @return Explicit phase, never inferred from registration order. */
        [[nodiscard]] virtual SceneStructuralPreparationPhase PreparationPhase() const noexcept {
            return SceneStructuralPreparationPhase::DerivedResources;
        }

        /** @brief Names the one subsystem this participant owns. @return Stable owner category. */
        [[nodiscard]] virtual SceneStructuralOwner Owner() const noexcept = 0;
        /** @brief Prevalidates every attached/replacement baseline before any owner prepares a native candidate.
         * @param active Existing coherent scene. @param baselines Complete borrowed batch, including mixed baseline/group transactions.
         * @return Success or a typed failure preserving all owners. Default Physics ownership rejects unhandled trigger proof;
         * other owners may delegate to this no-op. No view or lease may be retained beyond this call.
         */
        [[nodiscard]] virtual Result<void> ValidateBaselines(const RuntimeSceneView &active,
                                                             std::span<const SceneBaselinePreparationView> baselines) const;
        /** @brief Prepares detached additions/removals without exposing native state or running gameplay hooks.
         * @param active Existing Scene, borrowed only for this call.
         * @param created Complete candidate entities, with generation-qualified parent references.
         * @param destroyed Existing entities retired by the same transaction.
         * @return Owned unpublished candidate. Its destruction rolls back uncommitted owner work.
         */
        [[nodiscard]] virtual Result<std::unique_ptr<SceneStructuralCandidate>> Prepare(const RuntimeSceneView &active,
                                                                                        std::span<const RuntimeEntityView> created,
                                                                                        std::span<const EntityRef> destroyed) = 0;

        /** @brief Supplies exact candidate hierarchy for owners that need parent transforms before publication.
         * The hierarchy and returned entity views are borrowed only for this call.
         */
        [[nodiscard]] virtual Result<std::unique_ptr<SceneStructuralCandidate>> PrepareWithHierarchy(
            const RuntimeSceneView &active, std::span<const RuntimeEntityView> created, std::span<const EntityRef> destroyed,
            const SceneStructuralHierarchyView &) {
            return Prepare(active, created, destroyed);
        }
    };

    /** @brief Allocation-free owner-thread Scene borrow; invalidated by structural commit or owner retirement.
     * @details A weak lifetime observation never retains Scene/component storage. Cached identity values remain
     * available after retirement; storage queries reject expired or foreign-thread borrows before accessing the owner.
     */
    class RuntimeSceneView final {
    public:
        RuntimeSceneView() = default;
        /** @brief Checks owner-thread access, owner lifetime and the structural revision captured at acquisition.
         * @return False for empty, retired, structurally stale or foreign-thread views, without dereferencing a retired owner.
         */
        [[nodiscard]] bool IsCurrent() const noexcept;
        /** @brief Compares the captured non-owning Scene incarnation evidence.
         * @param other Another view, possibly captured at a different structural revision.
         * @return True only for two views of the same actual owner. Call IsCurrent separately before reading storage.
         */
        [[nodiscard]] bool SameIncarnation(const RuntimeSceneView &other) const noexcept;
        /** @brief Returns the exact committed structural revision captured by this current view.
         * @return Non-zero revision when current, or zero for an empty, expired, foreign-thread or structurally stale view.
         */
        [[nodiscard]] std::uint64_t StructuralRevision() const noexcept;
        /** @brief Returns the copied owning runtime identity, including after retirement. */
        [[nodiscard]] SceneRuntimeId RuntimeId() const noexcept;
        /** @brief Returns the copied logical definition identity, including after retirement. */
        [[nodiscard]] SceneDefinitionId DefinitionId() const noexcept;
        /** @brief Returns the copied activated authored revision, including after retirement. */
        [[nodiscard]] SceneDefinitionRevision DefinitionRevision() const noexcept;
        /** @brief Returns the copied preparation registry revision, including after retirement. */
        [[nodiscard]] Assets::AssetRegistryRevision AssetRegistryRevision() const noexcept;
        /** @brief Returns the number of allocated slots, including inactive and retired slots. */
        [[nodiscard]] std::size_t SlotCount() const noexcept;
        /** @brief Returns an active slot view or an empty value for inactive/out-of-range slots. @param slot Zero-based
         * slot index. @return Borrowed active entity view when present. */
        [[nodiscard]] std::optional<RuntimeEntityView> EntityAt(std::size_t slot) const noexcept;
        /** @brief Finds exact independent baseline ownership. @param id Stable baseline identity.
         * @return Borrowed committed ownership, or empty for a stale view or absent baseline. */
        [[nodiscard]] std::optional<SceneBaselineAttachmentView> FindBaseline(SceneDefinitionId id) const noexcept;
        /** @brief Returns committed independent baseline count; zero for a stale view. */
        [[nodiscard]] std::size_t BaselineCount() const noexcept;
        /** @brief Resolves a stable authored identity without allocation. @param object Non-zero authored identity. @return
         * Current runtime reference when mapped. */
        [[nodiscard]] std::optional<EntityRef> Find(SceneObjectId object) const noexcept;
        /** @brief Resolves one scene-owned cooked payload without allocation. @param id Stable asset identity. @return
         * Borrowed payload while this view remains current, or empty when absent. */
        [[nodiscard]] std::optional<RuntimeSceneAssetView> FindAsset(Assets::AssetId id) const noexcept;
        /** @brief Validates and returns one runtime entity view. @param entity Generation-checked reference to validate.
         * @return Borrowed entity view or a typed stale-reference error. */
        [[nodiscard]] Result<RuntimeEntityView> Get(EntityRef entity) const;

    private:
        friend class RuntimeScene;
        explicit RuntimeSceneView(const RuntimeScene &scene) noexcept;
        const RuntimeScene *scene_{};
        std::weak_ptr<const std::uint8_t> lifetime_;
        std::thread::id ownerThread_;
        SceneRuntimeId runtimeId_;
        SceneDefinitionId definitionId_;
        SceneDefinitionRevision definitionRevision_;
        Assets::AssetRegistryRevision assetRegistryRevision_;
        std::uint64_t structuralRevision_{};
    };

    /** @brief Owner of one instantiated scene registry and all typed component values. */
    class RuntimeScene final {
    public:
        /** @brief Instantiates an assetless validated definition into a fresh runtime domain. Asset-bearing definitions
         * must use RuntimeSceneService::QueuePreparation. @param definition Validated immutable construction input.
         * @param runtimeId Unique non-zero runtime identity. @param config Generation retirement policy. @return Owned
         * scene or a typed construction error. */
        [[nodiscard]] static Result<std::unique_ptr<RuntimeScene>> Create(const RuntimeSceneDefinition &definition,
                                                                          SceneRuntimeId runtimeId, RuntimeSceneConfig config = {});

        /** @brief Releases scene-owned VFX simulation; independent immutable snapshots remain alive. */
        ~RuntimeScene();
        /** @brief Attaches one fully prepared world before scene activation.
         * @param world Exact scene-scoped prepared CPU effects. @param origin Captured render origin, copied into scene storage.
         * @param originRevision Non-zero origin generation. @return Success or typed invalid/repeated attachment failure.
         * @details Host composition owns preparation. This transfers simulation ownership; no service discovery occurs.
         */
        [[nodiscard]] Result<void> AttachVfxWorld(std::unique_ptr<Vfx::VfxWorld> world, const Math::WorldCoordinate64 &origin,
                                                  std::uint64_t originRevision);

        /** @brief Borrows this scene's live VFX owner for typed gameplay/simulation commands. @return World or null. */
        [[nodiscard]] Vfx::VfxWorld *VfxWorld() noexcept {
            return vfxWorld_.get();
        }

        /** @brief Captures the sole live-effect render channel on the owning extraction phase.
         * @param frame One-based host frame. @param flashes Host-projected policy for tagged effects.
         * @return Retained immutable values and complete overload report.
         */
        [[nodiscard]] Vfx::VfxExtractionOutcome CaptureVfx(std::uint64_t frame,
                                                           Vfx::VfxFlashPolicy flashes = Vfx::VfxFlashPolicy::Present) noexcept;

        struct ResolvedAsset {
            SceneAssetDependency dependency;
            std::shared_ptr<const std::vector<std::uint8_t>> payload;
        };

        /** @brief Constructs one cold Scene owner and its non-owning view lifetime observation.
         * @param runtimeId Exact runtime incarnation. @param definitionId Logical definition.
         * @param revision Authored revision. @param config Generation policy.
         * @param assetRevision Registry revision used for preparation. @param assets Resolved payload buffer consumed by swap.
         * Callers retaining a buffer must explicitly copy it before passing the detached copy as an rvalue.
         * @throws std::bad_alloc When the cold lifetime observation cannot be allocated.
         * @pre Construction, storage queries, mutation and destruction occur on the same owner thread.
         */
        RuntimeScene(SceneRuntimeId runtimeId, SceneDefinitionId definitionId, SceneDefinitionRevision revision, RuntimeSceneConfig config,
                     Assets::AssetRegistryRevision assetRevision, std::vector<ResolvedAsset> &&assets);
        RuntimeScene(const RuntimeScene &) = delete;
        RuntimeScene &operator=(const RuntimeScene &) = delete;
        RuntimeScene(RuntimeScene &&) = delete;
        RuntimeScene &operator=(RuntimeScene &&) = delete;
        /** @brief Returns an allocation-free immutable borrow, or an empty view on a foreign thread. */
        [[nodiscard]] RuntimeSceneView View() const noexcept;
        /** @brief Applies a structural batch atomically, leaving the scene unchanged on failure. @param commands
         * Owner-thread command batch consumed by the operation. @return Created-token resolutions and destroy count, or the
         * first typed error. Resource-bearing groups require RuntimeSceneService's authoritative registry path. */
        [[nodiscard]] Result<StructuralCommitResult> Commit(const SceneCommandBuffer &commands);

    private:
        friend class RuntimeSceneView;
        friend class RuntimeSceneService;
        struct RuntimeSceneStorage;
        /** @brief Atomically applies validated initial poses to this private candidate, preserving topology generations. */
        [[nodiscard]] Result<void> ApplyInitialPlacements(std::span<const SceneInitialPlacement> placements);

        /** @brief Only the Scene service friend selects private materialization; ordinary public commits cannot defer native owners. */
        enum class CommitPurpose : std::uint8_t {
            Ordinary,
            RestoreMaterialization,
            ReplicaTransforms
        };
        [[nodiscard]] Result<void> PrepareGroupPublication(const SceneCommandBuffer &commands, const RuntimeSceneStorage &candidate,
                                                           const StructuralCommitResult &result,
                                                           std::vector<std::unique_ptr<SceneStructuralCandidate>> &owners) const;
        /** @brief Prepares the command-scoped owner for an exact committed or detached baseline. */
        [[nodiscard]] Result<void> PrepareBaselinePublication(const SceneCommandBuffer &commands, const RuntimeSceneStorage &candidate,
                                                              std::vector<std::unique_ptr<SceneStructuralCandidate>> &owners) const;
        /** @brief Validates and retains one command-scoped candidate without publishing it. */
        [[nodiscard]] Result<void> PrepareCommandOwner(const SceneGroupPublication &publication, std::span<const EntityRef> members,
                                                       bool creating, std::vector<std::unique_ptr<SceneStructuralCandidate>> &owners) const;
        /** @brief Publishes the structural aggregate and makes any tracked result visible before notifying owners.
         * @param commands Structural intent to prepare and validate.
         * @param registry Optional current registry owner used by resource admission.
         * @param participants Other owners that prepare and publish with the Scene.
         * @param notificationError Optional destination for post-publication diagnostics.
         * @param purpose Selects ordinary commit or the Scene service's private restore and replica operations.
         * @param trackedResult Optional destination for the committed result before notifications run.
         * @return Failure before publication, or success with the committed result when it was not transferred to tracked storage.
         */
        [[nodiscard]] Result<StructuralCommitResult> CommitWithRegistry(
            const SceneCommandBuffer &commands, const Assets::AssetRegistry *registry,
            std::span<const std::unique_ptr<SceneStructuralParticipant>> participants = {},
            std::optional<Error> *notificationError = nullptr, CommitPurpose purpose = CommitPurpose::Ordinary,
            std::optional<StructuralCommitResult> *trackedResult = nullptr);

        enum class ChildActivationAdmission : std::uint8_t {
            Unsupported,
            ExplicitHost
        };
        [[nodiscard]] static Result<std::unique_ptr<RuntimeScene>> CreateResolved(
            const RuntimeSceneDefinition &definition, SceneRuntimeId runtimeId, RuntimeSceneConfig config,
            Assets::AssetRegistryRevision assetRevision, std::vector<ResolvedAsset> &&assets,
            ChildActivationAdmission children = ChildActivationAdmission::Unsupported);

        struct Slot {
            std::uint32_t generation{1};
            bool active{};
            bool retired{};
            std::optional<SceneObjectId> authoredObject;
            std::optional<EntityId> parent;
            Math::Transform localTransform;
            std::optional<Math::Transform> replicaPresentationTransform;
            std::optional<PrimitiveMeshDescriptor> primitiveMesh;
            RuntimeComponentSet components;
            std::optional<SceneDefinitionId> baselineOwner;
            std::shared_ptr<const std::vector<RuntimeGroupAssetLease>> groupResources;
            std::shared_ptr<const void>
                groupIdentity; /**< Actual Scene-issued whole-occurrence ownership, separate from resource sharing. */
            std::shared_ptr<const std::vector<RuntimeResolvedGroupReference>> groupReferences;
            std::shared_ptr<const std::vector<Assets::AssetId>> groupSpawnLineage;
            std::shared_ptr<const std::vector<ResolvedGroupPhysicsBodyReference>> groupPhysicsReferences;
        };

        struct BaselineAttachment final {
            SceneDefinitionId id;
            SceneDefinitionRevision revision;
            std::vector<EntityId> entities;
            std::shared_ptr<const std::vector<RuntimeGroupAssetLease>> resources;
            std::shared_ptr<const SceneBaselineOwnership> ownership;
        };

        /** @brief Copyable transactional state without a runtime-domain identity. */
        struct RuntimeSceneStorage {
            std::vector<BaselineAttachment> baselines = std::vector<BaselineAttachment>(std::size_t{0});
            std::vector<Slot> slots = std::vector<Slot>(std::size_t{0});
            std::vector<std::uint32_t> freeList = std::vector<std::uint32_t>(std::size_t{0});
            std::vector<std::pair<SceneObjectId, EntityId>> authoredIndex = std::vector<std::pair<SceneObjectId, EntityId>>(std::size_t{0});
        };

        struct CommandApplier;
        [[nodiscard]] static Result<void> ValidateBaselineCapacity(const RuntimeSceneStorage &storage,
                                                                   const RuntimeSceneDefinition &definition, std::size_t resourceCount,
                                                                   SceneBaselineAttachmentLimits limits);
        [[nodiscard]] Result<void> ApplyBaseline(RuntimeSceneStorage &storage,
                                                 const SceneCommandBuffer::AttachBaselineCommand &command) const;
        [[nodiscard]] Result<void> RemoveBaseline(RuntimeSceneStorage &storage, SceneDefinitionId id, SceneDefinitionRevision revision,
                                                  const SceneBaselineOwnership &ownership) const;
        [[nodiscard]] Result<void> BindBaselineReferences(RuntimeSceneStorage &storage, const BaselineAttachment &baseline) const;
        [[nodiscard]] Result<EntityRef> CreateEntity(RuntimeSceneStorage &storage, const RuntimeEntityCreateInfo &info) const;
        /** @brief Inserts one fully admitted entity into private candidate storage.
         * @param storage Unpublished construction or structural-transaction candidate.
         * @param info Schema-valid input with admitted parent and a unique authored identity, when present.
         * @return Generation-qualified entity reference or the existing slot-capacity failure.
         * @pre The caller has proved schema, parent validity and authored identity uniqueness before any mutation.
         */
        [[nodiscard]] Result<EntityRef> InsertValidatedEntity(RuntimeSceneStorage &storage, const RuntimeEntityCreateInfo &info) const;
        [[nodiscard]] Result<void> DestroyEntity(RuntimeSceneStorage &storage, EntityRef entity) const;
        [[nodiscard]] bool IsValid(const RuntimeSceneStorage &storage, EntityRef entity) const noexcept;

        std::shared_ptr<const std::uint8_t> viewLifetime_; /**< Cold liveness only; views never pin Scene/component storage. */
        const std::thread::id ownerThread_{std::this_thread::get_id()};
        std::unique_ptr<Vfx::VfxWorld> vfxWorld_;
        Math::WorldCoordinate64 vfxOrigin_{};
        std::uint64_t vfxOriginRevision_{};
        SceneRuntimeId runtimeId_;
        SceneDefinitionId definitionId_;
        SceneDefinitionRevision definitionRevision_;
        Assets::AssetRegistryRevision assetRegistryRevision_;
        std::vector<ResolvedAsset> assets_;
        RuntimeSceneConfig config_;
        RuntimeSceneStorage storage_;
        std::uint64_t structuralRevision_{1};
    };

    /** @brief Runtime lifecycle participant owning active, pending, and structural scene state. */
    class RuntimeSceneService final : public RuntimeLifecycleParticipant {
    public:
        /** @brief Creates an assetless scene service for editor previews and headless typed-scene tests. */
        RuntimeSceneService();
        /** @brief Creates an assetless service with an explicitly assigned first runtime identity.
         * @param initialRuntimeId First candidate identity; zero leaves preparation inadmissible.
         * @details Each completely prepared private aggregate consumes one identity; failed preparation retains it.
         * Identities advance monotonically without reuse; exhausting uint64 rejects further preparation.
         * Zero is rejected by preparation before participant, restore or publication callbacks, not by construction.
         * The host must reserve a disjoint identity range when multiple services coexist; a seed alone does not establish uniqueness.
         */
        explicit RuntimeSceneService(SceneRuntimeId initialRuntimeId);
        /** @brief Creates a scene service with borrowed asset services. @param registry Registry that outlives this
         * service. @param loads Load service that outlives this service. @param limits Per-candidate preparation limits. */
        RuntimeSceneService(Assets::AssetRegistry &registry, Assets::AssetLoadService &loads, RuntimeSceneAssetLimits limits = {});
        /** @brief Creates an asset-backed service with an explicitly assigned first runtime identity.
         * @param registry Registry that outlives this service. @param loads Load service that outlives this service.
         * @param limits Per-candidate preparation limits. @param initialRuntimeId First candidate identity.
         * @details Uses the same nonzero, monotonic and exhaustion contract as the assetless seeded constructor.
         */
        RuntimeSceneService(Assets::AssetRegistry &registry, Assets::AssetLoadService &loads, RuntimeSceneAssetLimits limits,
                            SceneRuntimeId initialRuntimeId);
        ~RuntimeSceneService() override;
        /** @brief Binds one replica transform writer to the application's actual Runtime scheduler before startup.
         * @param source Exact live scheduler issuer retained by the Scene owner.
         * @return Success or typed invalid, duplicate, or late binding failure.
         * @details This binding grants no receipt or object authority. Only a live dispatch from this issuer can open
         * the transform safe point, and the caller still supplies the exact active Scene view and per-command admissions.
         * A replacement Scene may bind on the same owner lane during its live travel callback. */
        [[nodiscard]] Result<void> BindReplicaTransformDispatch(RuntimeDispatchSource source);
        /** @brief Atomically publishes one admitted replica transform batch during the bound Scene safe point.
         * @param expected Exact currently published incarnation and structural revision, borrowed on the owner lane.
         * @param commands Nonempty local transform batch with each command's Scene and cancellation admission. Other mutation kinds are
         * refused.
         * @param evidence Live callback evidence from the bound issuer's CommitDeferredLifecycleChanges dispatch.
         * @return Success only after the complete Scene transaction is published. Failure preserves the prior Scene.
         * @details Enabled Character actors receive a presentation pose. Their simulation transform remains owned
         * by Character. The batch does not consume a pending work queue, invoke lifecycle phases, or expose mutable storage. */
        [[nodiscard]] Result<void> CommitReplicaTransformBatch(const RuntimeSceneView &expected, const SceneCommandBuffer &commands,
                                                               const RuntimeDispatchEvidence &evidence);
        /** @brief Adds one owned activation participant before startup. @param participant Non-null unique owner.
         * @return Success or a typed invalid-input/lifecycle error. */
        [[nodiscard]] Result<void> AddActivationParticipant(std::unique_ptr<SceneActivationParticipant> participant);
        /** @brief Queues validated preparation and later safe-point activation. Asset-bearing definitions pin the current
         * registry snapshot and load through the injected service. @param definition Borrowed immutable scene definition;
         * the operation retains an independent copy inside its allocation boundary. @param config Generation retirement policy.
         * @return Success when accepted, or a typed immediate validation/admission error. */
        [[nodiscard]] Result<void> QueuePreparation(const RuntimeSceneDefinition &definition, RuntimeSceneConfig config = {});
        /** @brief Queues detached preparation with an additional owned pure publication check.
         * @param definition Borrowed immutable complete runtime definition copied into the operation inside its allocation boundary.
         * @param publicationCheck Optional predicate retained through preparation and revalidated before aggregate publication.
         * @param config Generation retirement policy.
         * @return Owned receipt for a nonnull check; deferred failures preserve the active scene and reach TakeOperationError().
         * Ordinary null-check preparation succeeds with an unobservable receipt; QueuePreparation preserves its void result.
         * @details Existing cancellation, replacement and shutdown paths retire the predicate with the pending operation.
         */
        [[nodiscard]] Result<ScenePublicationReceipt> QueuePreparationWithPublicationCheck(
            const RuntimeSceneDefinition &definition, std::unique_ptr<ScenePublicationCheck> publicationCheck,
            RuntimeSceneConfig config = {});
        /** @brief Stages a parent and its exact direct children as one cold activation.
         * @param definition Parent definition with fully resolved cooked child references.
         * @param children Verified child definitions in the exact parent occurrence order.
         * @param cancellation Parent operation lifetime. Cancellation before publication rejects the complete aggregate.
         * @return Success or typed failure. Deferred rejection preserves the current published parent and child set.
         * @pre The host verifies each child payload digest and supported owner composition before admission.
         * This installed route initially supports only assetless direct Core ECS leaf Scenes.
         */
        [[nodiscard]] Result<void> QueuePreparationWithActivatedChildren(const RuntimeSceneDefinition &definition,
                                                                         std::vector<RuntimeSceneDefinition> children,
                                                                         const CancellationToken &cancellation);
        /** @brief Queues a composite save restore through the existing exclusive Scene admission path.
         * @param definition Borrowed validated compatible immutable authored defaults; pending preparation retains an independent copy.
         * @param restore Non-null owned restore composition, retained through pending preparation/rollback.
         * @param config Generation retirement policy.
         * @return Typed admission result; failed/pending owner preparation never publishes a partial Scene.
         * @details Normal QueuePreparation callers retain their existing block preparation behavior.
         */
        [[nodiscard]] Result<void> QueuePreparationWithRestore(const RuntimeSceneDefinition &definition,
                                                               std::unique_ptr<SceneAggregateRestore> restore,
                                                               RuntimeSceneConfig config = {});
        /** @brief Queues transactional active-scene unload; repeated unload with no pending transition is harmless.
         * @return Success on admission, or typed shutdown/reentrant/structural-operation rejection.
         * @details Deferred retirement preparation or validation failure preserves the Scene and all owner roots, and reaches
         * TakeOperationError(). Forced Shutdown revokes directly and never depends on fallible retirement preparation.
         */
        [[nodiscard]] Result<void> QueueUnload();
        /** @brief Queues one structural batch against the current active scene. @param commands Batch consumed on success.
         * @return Success or a typed state/pending-operation error. */
        [[nodiscard]] Result<void> QueueStructuralCommands(SceneCommandBuffer commands);
        /** @brief Reports whether the owner lane can queue one structural batch now.
         * @return False when no Scene is active, the service is closed, or another lifecycle operation owns the slot.
         * @details This does not validate a particular command buffer or reserve the slot.
         */
        [[nodiscard]] bool CanQueueStructuralCommands() const noexcept;
        /** @brief Queues a Scene transaction with dedicated completion evidence without consuming global host notifications.
         * @param commands Complete owner-lane command batch.
         * @return Retainable read-only receipt or rejection without queued work. No callback is invoked by observation.
         */
        [[nodiscard]] Result<std::shared_ptr<const SceneStructuralReceipt>> QueueTrackedStructuralCommands(SceneCommandBuffer commands);
        /** @brief Cancels a single queued baseline attachment/retirement without touching resident state.
         * @param scene Exact active runtime domain. @param baseline Exact queued baseline identity.
         * @param ownership Exact immutable operation evidence, including pending revision and attempt generation.
         * @return Success or typed stale/invalid/lifecycle result; foreign or mixed batches are preserved.
         */
        [[nodiscard]] Result<void> CancelPendingBaseline(SceneRuntimeId scene, SceneDefinitionId baseline,
                                                         const SceneBaselineOwnership &ownership);
        /** @brief Registers exactly one explicit owner adapter before service startup.
         * @param participant Owned adapter; its borrowed subsystem authority outlives the service.
         * @return Success or null/duplicate/late registration failure without replacing another owner.
         */
        [[nodiscard]] Result<void> AddStructuralParticipant(std::unique_ptr<SceneStructuralParticipant> participant);
        /** @brief Observes the actual next unconsumed Scene runtime identity without reserving or consuming it.
         * @pre Called on the service construction/owner lane; violation fails the ownership invariant.
         * @return Exact current cursor; zero means identity space was exhausted and must stay zero when carried to a new service.
         * @details Allocation-free observation. Hosts carry this value after actual Save/Scene settlement and before service teardown
         * to avoid reusing identities consumed by complete private aggregates, including later rejected publications.
         * Early failed preparation does not consume an identity. This is not a new identity issuer or a global reservation.
         */
        [[nodiscard]] SceneRuntimeId NextRuntimeId() const noexcept;
        /** @brief Checks exact owner-lane identity of this service's actual unpublished restore candidate.
         * @param candidate Borrowed candidate object. @return False for foreign/active/equal-ID substitute Scenes.
         * @details Pure composition evidence; grants no mutation, retention or publication authority.
         */
        [[nodiscard]] bool IsRestoreCandidate(const RuntimeScene &candidate) const noexcept;
        /** @brief Observes the exact private Scene undergoing initial Streamed activation on the owner lane.
         * @param candidate Current view supplied to an activation participant.
         * @return True for this service's still-private startup aggregate and exact structural revision.
         * @details Pure identity check for composed data owners; grants no mutation or publication authority.
         */
        [[nodiscard]] bool IsInitialStreamedCandidate(const RuntimeSceneView &candidate) const noexcept;
        /** @brief Returns the current immutable active scene view. */
        [[nodiscard]] std::optional<RuntimeSceneView> ActiveScene() const noexcept;
        /** @brief Borrows a ready direct child of the currently published parent, by authored occurrence.
         * @param parent Exact published parent runtime. @param occurrence Stable authored child ID.
         * @return Current child view or absence while pending, replaced, cancelled or on another lane.
         */
        [[nodiscard]] std::optional<RuntimeSceneView> ActiveChildScene(SceneRuntimeId parent, SceneInstanceId occurrence) const noexcept;
        /**
         * @brief Clones the active prepared scene into a separate runtime domain.
         * @param runtimeId Unique identity for the clone; must not match the active domain.
         * @return Independent topology/component state, or VfxErrors::SceneCloneUnavailable for attached VFX.
         * @details VFX clones require explicit host preparation/admission and cannot silently omit live effects.
         */
        [[nodiscard]] Result<std::unique_ptr<RuntimeScene>> CloneActive(SceneRuntimeId runtimeId) const;
        /** @brief Returns and clears the newest structural commit result. */
        [[nodiscard]] std::optional<StructuralCommitResult> TakeStructuralCommitResult();
        /** @brief Returns and clears the newest recoverable operation error. */
        [[nodiscard]] std::optional<Error> TakeOperationError();
        /** @brief Retries only explicit published transient cleanup outside the publication gate.
         * @return True after all opted-in transient preparation is retired, false while pending, or original cleanup error.
         * @details Active Scene/core/reference/physics ownership is preserved. Failure is not a rolled-back Load.
         * @pre Call on the Scene lifecycle owner outside another lifecycle mutation. */
        [[nodiscard]] Result<bool> RetirePublishedRestorePreparation();

        [[nodiscard]] Result<void> Startup(const CancellationToken &cancellation) override;

        /** @brief Stages the host's committed preference for the next extraction.
         * @param policy Visibility of tagged VFX output. Published frames and live simulation retain their state.
         * @pre Called on the Scene owner thread before RenderExtraction.
         */
        void StageVfxFlashPolicy(Vfx::VfxFlashPolicy policy) noexcept;

        /** @brief Returns the current extraction phase's retained VFX frame and typed overload evidence.
         * @return Scene-owner-thread borrowed result; renderer consumers copy its immutable snapshot lease.
         * @details A failed/blocked extraction publishes an empty snapshot, never a stale prior frame.
         */
        [[nodiscard]] const Vfx::VfxExtractionOutcome &VfxFrame() const noexcept {
            return vfxFrame_;
        }

        [[nodiscard]] Result<void> OnPhase(RuntimePhase phase, const FrameContext &context) override;
        [[nodiscard]] Result<void> OnFixedUpdate(const FixedStepContext &context) override;
        void Shutdown() noexcept override;

    private:
        friend class Detail::ActivatedSceneInstances;
        friend class Detail::StreamedSceneInstanceAccess;
        enum class TransitionKind : std::uint8_t {
            None,
            Activate,
            Unload
        };

        struct Preparation;
        struct AggregateTransfer;
        struct RestoreCandidateCommands;
        struct LifecycleMutation;

        /** @brief Borrowed asset preparation authorities and their owned admission limits.
         * @details The registry and load service outlive this owner-thread scene service; assetless services retain null borrows.
         */
        struct BorrowedAssetPreparationServices final {
            Assets::AssetRegistry *registry{};
            Assets::AssetLoadService *loads{};
            RuntimeSceneAssetLimits limits{};
        };

        struct SceneAggregate final {
            SceneAggregate() = default;
            SceneAggregate(const SceneAggregate &) = delete;
            SceneAggregate &operator=(const SceneAggregate &) = delete;
            SceneAggregate(SceneAggregate &&) noexcept = default;
            SceneAggregate &operator=(SceneAggregate &&) noexcept = default;

            std::unique_ptr<RuntimeScene> scene;
            std::vector<std::unique_ptr<SceneActivationCandidate>> candidates;
            SceneCanonicalDatasetProjection datasets{SceneCanonicalDatasetProjection::Absent};
            std::unique_ptr<SceneAggregateRestore> restore; /**< Pins committed identity/fixup/module roots until Scene retirement. */
        };

        [[nodiscard]] Result<void> BeginPreparation(const RuntimeSceneDefinition &definition, RuntimeSceneConfig config);
        /** @brief Admits ordinary root preparation or one sealed startup baseline from the Streamed integration. */
        [[nodiscard]] Result<ScenePublicationReceipt> QueuePreparationInternal(const RuntimeSceneDefinition &definition,
                                                                               std::unique_ptr<ScenePublicationCheck> publicationCheck,
                                                                               RuntimeSceneConfig config,
                                                                               std::optional<SceneCommandBuffer> initialStreamed);
        /** @brief Rechecks startup cell admission before asynchronous work or the final aggregate transfer. */
        [[nodiscard]] Result<void> ValidateInitialStreamedAdmission(SceneRuntimeId runtime, const CancellationToken &cancellation) const;
        /** @brief Stages the validated runtime scene and its detached participant candidates without publication. */
        [[nodiscard]] Result<void> StageCandidate(const RuntimeSceneDefinition &definition, RuntimeSceneConfig config,
                                                  Assets::AssetRegistryRevision revision,
                                                  std::vector<RuntimeScene::ResolvedAsset> &&assets);
        [[nodiscard]] Result<void> PopulatePreparationEntries(Preparation &prep, const RuntimeSceneDefinition &definition) const;
        [[nodiscard]] Result<void> ReusePreparationPayload(Preparation &preparation, std::size_t entry) const;
        [[nodiscard]] Result<void> AppendPreparationDependency(const SceneAssetDependency &dependency);
        [[nodiscard]] Result<void> DiscoverPreparationDependencies(const CancellationToken &cancellation);
        [[nodiscard]] Result<void> DiscoverPreparationEntry(std::size_t entry, const CancellationToken &cancellation);
        [[nodiscard]] Result<std::vector<SceneAssetDependency>> InvokePreparationDiscovery(std::size_t entry, std::size_t participant,
                                                                                           const CancellationToken &cancellation);
        [[nodiscard]] Result<void> MergePreparationDependencies(std::span<const SceneAssetDependency> dependencies);
        [[nodiscard]] Result<void> ProcessCompletedPreparationLoads(const CancellationToken &cancellation);
        [[nodiscard]] Result<void> CompletePreparationDefinition();
        [[nodiscard]] Result<void> FinalizePreparation();
        void AdvancePreparation(const CancellationToken &cancellation);
        void CancelPreparation(bool waitForCompletion) noexcept;
        [[nodiscard]] Result<void> SubmitPreparationLoads();
        [[nodiscard]] Result<void> PrepareParticipants(const RuntimeSceneDefinition &definition);
        [[nodiscard]] Result<void> PrepareParticipantPhase(const RuntimeSceneDefinition &definition, SceneActivationPhase phase);
        [[nodiscard]] Result<void> CommitDeferredChanges(const FrameContext &context);
        /** @brief Prepares and validates all unload owners before the existing no-fail lifecycle publication boundary. */
        [[nodiscard]] Result<void> RetireActiveScene(const CancellationToken &cancellation);
        /** @brief Waits for owners and validates every candidate before any ownership transfer.
         * @return Ready, pending, or the original typed preparation/validation failure. */
        [[nodiscard]] Result<bool> PreparePendingPublication(const FrameContext &context);
        /** @brief Transfers all prepared roots and retains the retired aggregate through completion observers.
         * @return Success or the original pre-transfer gate failure. */
        [[nodiscard]] Result<void> PublishPendingAggregate();
        /** @brief Records rejection and retires unpublished candidates while retaining the authority through cleanup. */
        void RejectPendingPublication(Error error);
        /** @brief Retires only an unpublished queue receipt; already published identities remain immutable. */
        void RetirePublicationReceipt(ScenePublicationStatus status) noexcept;
        /** @brief Advances pending Activated children only on this service's canonical lifecycle cutoff. */
        void ProgressActivatedInstances(const FrameContext &context);
        /** @brief Checks the exact owning parent again at the child aggregate transfer boundary. */
        [[nodiscard]] Result<void> ValidateActivatedParentPublication() const;
        /** @brief Closes every child of the retiring aggregate before its subsystem owners are released. */
        void RetireActivatedInstances() noexcept;

        [[nodiscard]] Result<bool> RetirePublishedRestorePreparationInternal();
        static std::optional<Error> MakeRestoreRetirementFallback();
        std::optional<Error> restoreRetirementFallback_{MakeRestoreRetirementFallback()};
        std::thread::id restoreRetirementOwner_{std::this_thread::get_id()};
        SceneAggregate active_;
        Vfx::VfxExtractionOutcome vfxFrame_;
        Vfx::VfxFlashPolicy vfxFlashPolicy_{Vfx::VfxFlashPolicy::Present};
        std::unique_ptr<Detail::ActivatedSceneInstances> activatedInstances_;
        std::unique_ptr<Detail::InitialActivatedSceneChildren> initialActivatedChildren_;
        const RuntimeSceneService *activationParent_{}; /**< Private one-use Activated child publication fence. */
        SceneAggregate pending_;
        std::vector<std::unique_ptr<SceneActivationParticipant>> participants_;
        std::vector<std::unique_ptr<SceneStructuralParticipant>> structuralParticipants_;
        std::unique_ptr<Preparation> preparation_;
        std::unique_ptr<ScenePublicationCheck> publicationCheck_;
        std::shared_ptr<ScenePublicationDetail::State> publicationReceipt_;
        std::unique_ptr<SceneAggregateRestore> aggregateRestore_;
        std::optional<SceneCommandBuffer> initialStreamedCommands_; /**< One sealed attachment retained through root publication. */
        std::optional<SceneCommandBuffer> structuralCommands_;
        std::shared_ptr<SceneStructuralReceipt> structuralReceipt_;
        std::optional<StructuralCommitResult> structuralResult_;
        std::optional<Error> operationError_;
        std::uint64_t nextRuntimeId_{1};
        BorrowedAssetPreparationServices assetPreparationServices_{};
        RuntimeDispatchSource replicaTransformDispatch_; /**< Bound once before startup, read by the exact owner callback. */
        TransitionKind transition_{TransitionKind::None};
        bool started_{};
        bool shutdown_{};
        bool mutatingLifecycle_{}; /**< Rejects reentrant mutation during owned lifecycle callbacks and retirement. */
        bool shutdownDeferred_{};  /**< Shutdown waits until the current scoped lifecycle mutation returns. */
    };
}  // namespace Horo::Runtime
