#include "GuardCover.h"

#include "Horo/AI/AIErrors.h"
#include "Horo/Math/SceneMath.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Horo::Examples {
    /** @copydoc BuildGuardCoverExposure */
    Result<Physics::PhysicsRayQuery> BuildGuardCoverExposure(const Gameplay::TacticalCoverPoint &point, Math::Vec3 localPosition,
                                                             const GuardCoverExposureProfile &profile) {
        using Ray = Result<Physics::PhysicsRayQuery>;
        if (point.stance >= Gameplay::TacticalCoverStance::Count || !Math::IsFinite(point.direction) ||
            std::abs(Math::LengthSquared(point.direction) - 1.0F) >= 0.001F || !std::isfinite(profile.crouchedHeight) ||
            !std::isfinite(profile.standingHeight) || !std::isfinite(profile.distance) || profile.crouchedHeight < 0 ||
            profile.standingHeight <= profile.crouchedHeight || profile.distance <= 0)
            return Ray::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextInvalid));
        localPosition.y += point.stance == Gameplay::TacticalCoverStance::Crouched ? profile.crouchedHeight : profile.standingHeight;
        if (!Math::IsFinite(localPosition))
            return Ray::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextInvalid));
        return Ray::Success({localPosition, point.direction, profile.distance});
    }

    namespace {
        /** @brief Checks the three mandatory published facts before a candidate can rank. */
        bool Eligible(const std::array<AI::QueryTestSample, 3> &samples) {
            return std::ranges::all_of(samples, [](const AI::QueryTestSample &sample) {
                return sample.availability == AI::QueryTestAvailability::Available && sample.filter == true;
            });
        }

        /** @brief Prefers lower travel cost with stable authored-ID ordering at equal cost. */
        bool BetterCover(const GuardCoverObservation &candidate, double cost, const GuardCoverObservation *previous, double previousCost) {
            return !previous || cost < previousCost || (cost == previousCost && candidate.cover.id < previous->cover.id);
        }

        /** @brief Reads the selected live destination from the inventory and reserves its exact handle. */
        Result<std::optional<GuardCoverSelection>> ReserveCover(Gameplay::TacticalCoverRegistry &cover,
                                                                const Runtime::RuntimeSceneView &scene, Runtime::EntityRef guard,
                                                                const Gameplay::TacticalCoverHandle selected) {
            using Selection = Result<std::optional<GuardCoverSelection>>;
            const auto point = cover.Resolve(scene, selected);
            if (point.HasError())
                return Selection::Failure(point.ErrorValue());
            const auto receipt = cover.TryReserve(scene, selected, guard);
            if (receipt.HasError())
                return Selection::Failure(receipt.ErrorValue());
            if (!receipt.Value())
                return Selection::Success(std::nullopt);
            return Selection::Success(GuardCoverSelection{*receipt.Value(), point.Value().point.position});
        }
    }  // namespace

    /** @copydoc TrySelectGuardCover */
    Result<std::optional<GuardCoverSelection>> TrySelectGuardCover(Gameplay::TacticalCoverRegistry &cover,
                                                                   const Runtime::RuntimeSceneView &scene, const Runtime::EntityRef guard,
                                                                   const std::span<const GuardCoverObservation> observations,
                                                                   const AI::QueryStageId contentionStage) {
        using Selection = Result<std::optional<GuardCoverSelection>>;
        if (observations.size() > Gameplay::TacticalCoverRegistry::MaximumPoints)
            return Selection::Failure(MakeError(AI::AIErrors::EnvironmentQueryLimitExceeded));
        if (scene.Get(guard).HasError())
            return Selection::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextStale));
        if (!contentionStage.IsValid())
            return Selection::Failure(MakeError(AI::AIErrors::EnvironmentQuerySchemaInvalid));
        std::array<Gameplay::TacticalCoverId, Gameplay::TacticalCoverRegistry::MaximumPoints> identities;
        const auto observed = std::span{identities}.first(observations.size());
        std::ranges::transform(observations, observed.begin(), [](const auto &observation) {
            return observation.cover.id;
        });
        std::ranges::sort(observed);
        if (std::ranges::adjacent_find(observed) != observed.end())
            return Selection::Failure(MakeError(AI::AIErrors::EnvironmentQueryIdentityConflict));
        const GuardCoverObservation *best{};
        double bestCost{};
        for (const auto &observation : observations) {
            // Ranking is meaningful only when the same authored stages supplied each candidate's facts.
            if (observation.reachability.stage != observations.front().reachability.stage ||
                observation.visibility.stage != observations.front().visibility.stage)
                return Selection::Failure(MakeError(AI::AIErrors::EnvironmentQuerySchemaInvalid));
            const auto scored =
                cover.ScoreFor(scene, observation.cover, observation.reachability, observation.visibility, contentionStage, guard);
            if (scored.HasError())
                return Selection::Failure(scored.ErrorValue());
            const auto cost = observation.reachability.metric;
            if (!Eligible(scored.Value()) || !cost || !std::isfinite(*cost) || *cost < 0.0)
                continue;
            // A supplied exposure fraction must confirm that every ray was blocked.
            if (observation.visibility.metric.value_or(0.0) != 0.0)
                continue;
            if (BetterCover(observation, *cost, best, bestCost)) {
                best = &observation;
                bestCost = *cost;
            }
        }
        return best ? ReserveCover(cover, scene, guard, best->cover) : Selection::Success(std::nullopt);
    }
}  // namespace Horo::Examples
