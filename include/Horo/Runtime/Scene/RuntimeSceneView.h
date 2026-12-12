#pragma once

/** @file RuntimeSceneView.h @brief Generation-checked read access to a committed runtime scene. */

#include "Horo/Assets/AssetDependency.h"
#include "Horo/Assets/AssetPayloadLease.h"
#include "Horo/Assets/AssetRegistryRevision.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Gameplay/BehaviorTypeId.h"
#include "Horo/Gameplay/ComponentTypeId.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"
#include "Horo/Runtime/Scene/PhysicsComponentIdentity.h"
#include "Horo/Runtime/Scene/PrimitiveMeshDescriptor.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <variant>

namespace Horo::Math {
    struct Transform;
}

namespace Horo::Runtime {
    class RuntimeScene;
    class SceneBaselineOwnership;
    struct RuntimeComponentSet;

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

    /** @brief Typed Physics producer field receiving an exact runtime body reference after group reservation. */
    enum class GroupPhysicsReferenceKind {
        ColliderBody,
        ConstraintFirst,
        ConstraintSecond
    };

    /** @brief Exact existing member schema/occurrence inside one immutable runtime group. */
    struct RuntimeGroupMemberIdentity final {
        std::variant<Gameplay::ComponentTypeId, Gameplay::BehaviorTypeId> type;
        std::uint64_t instance{};
        [[nodiscard]] bool operator==(const RuntimeGroupMemberIdentity &) const noexcept = default;
    };

    /** @brief Exact generation-qualified external relationship with optional component compatibility. */
    struct RuntimeGroupExternalReference final {
        EntityRef entity;
        std::optional<Gameplay::ComponentTypeId> component;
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

    /** @brief Scene-owned generation-qualified result of a typed group reference fixup. */
    struct ResolvedGroupPhysicsBodyReference final {
        GroupPhysicsReferenceKind kind;
        std::size_t component{};
        EntityRef target;
        PhysicsBodySlotId body;
    };

    /** @brief Borrowed published ownership of one independent baseline in the canonical runtime domain. */
    struct SceneBaselineAttachmentView final {
        SceneDefinitionId id;
        SceneDefinitionRevision revision;
        std::span<const EntityId> entities;                /**< Generation-qualified slots owned by this baseline. */
        std::span<const RuntimeGroupAssetLease> resources; /**< Exact shared immutable closure, including empty baselines. */
        const SceneBaselineOwnership *ownership{};         /**< Immutable identity borrow; invalidated with this view. */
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

    /** @brief Allocation-free owner-thread Scene borrow; invalidated by structural commit or owner retirement.
     * @details A weak lifetime observation never retains Scene/component storage. Cached identity values remain
     * available after retirement; storage queries reject expired or foreign-thread borrows before accessing the owner.
     */
    class RuntimeSceneView final {
    public:
        /** @brief Non-owning incarnation evidence for publications that do not retain Scene access. */
        class IncarnationIdentity final {
        public:
            IncarnationIdentity() = default;

        private:
            friend class RuntimeSceneView;
            std::weak_ptr<const std::uint8_t> lifetime_;
        };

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
        /** @brief Compares this view with detached identity evidence, without accessing Scene storage. */
        [[nodiscard]] bool SameIncarnation(const IncarnationIdentity &identity) const noexcept;
        /** @brief Copies the weak incarnation identity for detached publications that cannot retain a Scene view. */
        [[nodiscard]] IncarnationIdentity Identity() const noexcept;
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
}  // namespace Horo::Runtime
