#pragma once

/** @file SceneActivationParticipant.h
 * @brief Host-owned preparation and publication contracts for detached Scene activation.
 */

#include "Horo/Assets/AssetDependency.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Horo {
    class CancellationToken;
}

namespace Horo::Runtime {
    class RuntimeScene;
    class RuntimeSceneDefinition;
    class RuntimeSceneView;
    struct RuntimeSceneAssetView;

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

    /** @brief Exact candidate entity and authoritative collision-root world pose, with no mutable Scene borrow. */
    struct SceneInitialPlacement final {
        EntityRef owner;
        Math::Vec3 position;
        Math::Quaternion heading;
    };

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
        [[nodiscard]] virtual Result<std::vector<Assets::AssetDependency>> DiscoverDependencies(const RuntimeSceneAssetView &asset,
                                                                                                const CancellationToken &cancellation,
                                                                                                std::size_t maximumReturnedDependencies) {
            (void)asset;
            (void)cancellation;
            (void)maximumReturnedDependencies;
            return Result<std::vector<Assets::AssetDependency>>::Success({});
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
}  // namespace Horo::Runtime
