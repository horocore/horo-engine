#pragma once

/** @file PhysicsStaticTileExecution.h
 * @brief Private safe-point transaction consuming accepted static tile receipts.
 */
#include "Horo/Physics/PhysicsCookedShapeCache.h"
#include "Horo/Physics/PhysicsStaticTileAdmission.h"
#include "Horo/Physics/PhysicsWorld.h"

namespace Horo::Physics::Detail {
    /** @brief Exact cache pin and Scene-owned placement and material evidence for a new tile version. */
    struct StaticTilePayload final {
        PhysicsCookedShapeLease lease;
        PhysicsPose pose;
        PhysicsSceneCollisionBinding collision;
    };

    /** @brief Retained with the native shape until its last world reference drains. */
    struct StaticTileSource final {
        PhysicsStaticTileReceipt receipt;
        PhysicsCookedShapeLease lease;
    };

    /** @brief Synchronous input to private native preparation. */
    struct StaticTilePlan final {
        PhysicsStaticTileReceipt receipt;
        PhysicsStaticTileUpdate update;
        std::optional<StaticTilePayload> payload;
    };

    /** @brief One bounded command, staged and resolved between joined ticks on the owning world thread.
     * @details Destruction aborts unpublished native storage. The host can retry an unacknowledged receipt.
     * The owner does not retain references to the producer registry or any borrowed payload bytes.
     */
    class PhysicsStaticTileExecution final {
    public:
        /** @brief Stages a complete submit, replacement or retirement without editing the live broadphase.
         * @param world Physics authority that issued the producer. @param admission Exact producer registry.
         * @param receipt Accepted update. @param payload One verified mesh for submit/replace, empty for retire.
         * @param lifetime Cancelled producer work is discarded before publication.
         * @return An exclusive publication command or an admission failure that leaves the receipt pending.
         */
        [[nodiscard]] static Result<std::unique_ptr<PhysicsStaticTileExecution>> Stage(PhysicsWorld &world,
                                                                                       const PhysicsStaticTileAdmission &admission,
                                                                                       PhysicsStaticTileReceipt receipt,
                                                                                       std::optional<StaticTilePayload> payload = {},
                                                                                       CancellationToken lifetime = {});

        /** @brief Rechecks the producer, world and cancellation fence before committing.
         * @param admission Original registry, which must serialize all admission operations on this lane.
         * @return Terminal receipt, or a stale/lifecycle error without editing the live scene.
         */
        [[nodiscard]] Result<PhysicsStaticTileReceipt> Publish(PhysicsStaticTileAdmission &admission);

    private:
        PhysicsStaticTileExecution(PhysicsStaticTileReceipt receipt, CancellationToken lifetime,
                                   std::unique_ptr<PhysicsSceneBodyPreparation> batch)
            : receipt_(receipt), lifetime_(std::move(lifetime)), batch_(std::move(batch)) {}

        const std::thread::id thread_{std::this_thread::get_id()};
        PhysicsStaticTileReceipt receipt_;
        CancellationToken lifetime_;
        std::unique_ptr<PhysicsSceneBodyPreparation> batch_;
    };
}  // namespace Horo::Physics::Detail
