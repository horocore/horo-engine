#pragma once

/** @file GuardCover.h
 * @brief Scene-owner composition for the guard example's cover selection.
 */
#include "Horo/Gameplay/TacticalCover.h"
#include "Horo/Physics/PhysicsQuery.h"

namespace Horo::Examples {
    /** @brief Sample host geometry; the cover catalog does not select these Physics inputs. */
    struct GuardCoverExposureProfile final {
        float crouchedHeight;
        float standingHeight;
        float distance;
    };

    /** @brief Builds the exposure ray for the authored stance and direction of one captured point.
     * @param point Exact captured cover point.
     * @param localPosition Its position already resolved in the host's current Physics frame.
     * @param profile Sample-owned offsets and distance in Physics local units.
     * @return Detached query input or typed invalid geometry. The host submits it with its current Physics publication.
     */
    [[nodiscard]] Result<Physics::PhysicsRayQuery> BuildGuardCoverExposure(const Gameplay::TacticalCoverPoint &point,
                                                                           Math::Vec3 localPosition,
                                                                           const GuardCoverExposureProfile &profile);

    /** @brief Detached reachability and threat visibility measured for one captured cover point. */
    struct GuardCoverObservation final {
        Gameplay::TacticalCoverHandle cover;
        AI::QueryTestSample reachability;
        AI::QueryTestSample visibility;
    };

    /** @brief Accepted cover receipt and its canonical world destination. */
    struct GuardCoverSelection final {
        Gameplay::TacticalCoverReservation reservation;
        Math::WorldCoordinate64 destination;
    };

    /** @brief Selects the lowest-cost reachable, occluded candidate available to this guard and reserves it.
     * @param cover Scene-owned cover inventory.
     * @param scene Current Scene publication on the owner lane.
     * @param guard Exact live guard that will own the reservation.
     * @param observations At most one observation per authored point, sharing the same reachability and visibility stage IDs.
     * @param contentionStage Distinct scoring stage reserved for cover contention.
     * @return The reserved destination, empty when no candidate qualifies, or a typed stale/invalid result.
     * @details Equal Navigation costs prefer the lower authored cover ID. Reselecting the same point reuses its receipt.
     * The caller releases the exact receipt
     * after movement failure, cancellation or departure. No layout or provider is discovered here.
     */
    [[nodiscard]] Result<std::optional<GuardCoverSelection>> TrySelectGuardCover(Gameplay::TacticalCoverRegistry &cover,
                                                                                 const Runtime::RuntimeSceneView &scene,
                                                                                 Runtime::EntityRef guard,
                                                                                 std::span<const GuardCoverObservation> observations,
                                                                                 AI::QueryStageId contentionStage);
}  // namespace Horo::Examples
