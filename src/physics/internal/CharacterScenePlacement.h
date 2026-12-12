#pragma once
/** @file CharacterScenePlacement.h
 * @brief Non-installed production Scene-to-Character initial-placement boundary; never an SDK export.
 */
#include "Horo/Physics/CharacterWorld.h"
#include "Horo/Runtime/Scene/SceneIdentity.h"

namespace Horo::Physics::Detail {
    class PhysicsSceneStateTarget;
}

namespace Horo::Character::Detail {
    /** @brief Grants the paired Scene host the ordinary single-spawn recovery with an authored world heading.
     * @details This boundary does not expose mutable Character implementation state or bypass placement guards.
     */
    class CharacterScenePlacement final {
    public:
        /** @brief Admits initial real collider queries for the exact paired private Scene without advancing simulation.
         * @param physics Activated owner with resident staged bodies, no tick and no prior query Scene binding.
         * @param character Prepared paired owner whose descriptor proves the exact Physics and Scene identity.
         * @param scene Exact candidate runtime identity, not a durable Scene definition ID.
         * @return Success or typed stale/lifecycle/affinity failure; no body pose, tick or publication changes.
         */
        [[nodiscard]] static Result<void> BindInitialQueries(Physics::PhysicsWorld &physics, const CharacterWorld &character,
                                                             Runtime::SceneRuntimeId scene);

        /** @brief Checks whether a Scene owner can retire the Physics member of its aggregate.
         * @param physics Owned world, including a failed or Null world that still needs teardown.
         * @return Success outside a fixed tick, or a typed affinity or active-step failure.
         */
        [[nodiscard]] static Result<void> ValidatePhysicsRetirement(const Physics::PhysicsWorld &physics);

        /** @brief Performs the existing bounded recovery and atomic placement once, preserving the supplied unit heading.
         * @param world Prepared owner world. @param handle Exact resident unspawned controller.
         * @param query Real paired Physics adapter. @param heading Validated initial world rotation.
         * @return Coherent placement or typed error with the same ownership and once-only semantics as SpawnController.
         */
        [[nodiscard]] static Result<CharacterPlacementResult> Spawn(CharacterWorld &world, const CharacterControllerHandle &handle,
                                                                    const CharacterPhysicsQueryContext &query, Math::Quaternion heading) {
            return world.SpawnControllerWithHeading(handle, query, heading);
        }

    private:
        friend class Horo::Physics::Detail::PhysicsSceneStateTarget;
        /** @brief Exact pending Physics Scene target only; rejects used/nonempty peers before reconstruction. */
        [[nodiscard]] static Result<void> ValidateEmptyPendingContinuation(CharacterWorld &, Physics::PhysicsWorld &,
                                                                           Runtime::SceneRuntimeId);
        /** @brief Adopts only the actual successfully restored Physics publication into a genuinely empty pending peer.
         * No simulation/events/cumulative completed-step count is manufactured. */
        [[nodiscard]] static Result<void> AdoptEmptyPendingContinuation(CharacterWorld &, Physics::PhysicsWorld &, Runtime::SceneRuntimeId);
    };
}  // namespace Horo::Character::Detail
