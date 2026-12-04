#pragma once

/** @file SceneStructuralParticipant.h
 * @brief Detached owner contracts for aggregate Scene group and baseline transactions.
 */

#include "Horo/AI/AIIdentity.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Runtime/Scene/RuntimeSceneView.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace Horo::Runtime {
    class RuntimeSceneDefinition;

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
}  // namespace Horo::Runtime
