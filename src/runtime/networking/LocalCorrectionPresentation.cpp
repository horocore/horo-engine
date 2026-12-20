#include "Horo/Network/LocalCorrectionPresentation.h"

#include "NetworkPresentationInternal.h"

#include <cmath>
#include <numbers>

namespace Horo::Network {
    namespace {
        /** @brief Visual offsets require finite positions and unchanged finite scale. */
        [[nodiscard]] bool CompatiblePoses(const Math::Transform &before, const Math::Transform &after) noexcept {
            return Math::IsFinite(before.scale) && before.scale == after.scale && Math::IsFinite(before.translation) &&
                   Math::IsFinite(after.translation);
        }

        /** @brief Avoid a rounding residual from multiplying equivalent unit rotations at a zero-angle threshold. */
        [[nodiscard]] Math::Quaternion VisualDelta(const Math::Quaternion before, const Math::Quaternion after) noexcept {
            if (before == after || before == Math::Quaternion{-after.x, -after.y, -after.z, -after.w})
                return Math::Quaternion::Identity();
            return Detail::CanonicalForBlend(before * after.Inverse());
        }
    }  // namespace

    /** @copydoc LocalCorrectionPresentation::Create */
    Result<LocalCorrectionPresentation> LocalCorrectionPresentation::Create(const LocalPresentationScope &scope,
                                                                            const LocalCorrectionPolicy policy) {
        using Outcome = Result<LocalCorrectionPresentation>;
        if (!scope.role.IsValid() || scope.role.role != ReplicationExecutionRole::AutonomousClient || !scope.scene.IsValid() ||
            !scope.admission.IsValid())
            return Outcome::Failure(MakeError(NetworkErrors::ReplicationRoleContextInvalid));
        if (!policy.decayTicks || policy.decayTicks > 1'000'000 || !std::isfinite(policy.maximumDistance) || policy.maximumDistance < 0 ||
            !(policy.maximumAngle >= 0 && policy.maximumAngle <= std::numbers::pi_v<float>))
            return Outcome::Failure(MakeError(NetworkErrors::NetworkClockInvalid));
        return Outcome::Success(LocalCorrectionPresentation(scope, policy));
    }

    /** @copydoc LocalCorrectionPresentation::Active */
    bool LocalCorrectionPresentation::Active(const LocalPresentationScope &current) noexcept {
        if (current != scope_) {
            retired_ = true;
            blending_ = false;
        }
        return !retired_;
    }

    /** @copydoc LocalCorrectionPresentation::Correct */
    LocalCorrectionResult LocalCorrectionPresentation::Correct(const LocalPresentationScope &current, const LocalCorrection &correction) {
        using enum LocalCorrectionResult;
        if (!Active(current))
            return Retired;
        if (!correction.tick || correction.sequence <= sequence_ || correction.tick < latestCommit_)
            return Stale;
        latestCommit_ = correction.tick;
        start_ = correction.tick;
        sequence_ = correction.sequence;
        blending_ = false;
        const auto &before = correction.displayed;
        const auto &after = correction.corrected;
        if (correction.discontinuity || !CompatiblePoses(before, after))
            return Snapped;
        const double x = double{before.translation.x} - after.translation.x;
        const double y = double{before.translation.y} - after.translation.y;
        const double z = double{before.translation.z} - after.translation.z;
        if (std::hypot(x, y, z) > policy_.maximumDistance)
            return Snapped;
        const auto from = before.rotation.TryNormalized();
        const auto to = after.rotation.TryNormalized();
        if (from.HasError() || to.HasError())
            return Snapped;
        const auto delta = VisualDelta(from.Value(), to.Value());
        const auto angle = 2.0F * std::atan2(std::hypot(delta.x, delta.y, delta.z), std::abs(delta.w));
        if (angle > policy_.maximumAngle)
            return Snapped;
        offset_ = {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
        rotation_ = delta;
        blending_ = true;
        return Blending;
    }

    /** @copydoc LocalCorrectionPresentation::Present */
    Math::Transform LocalCorrectionPresentation::Present(const LocalPresentationScope &current, const std::uint64_t tick,
                                                         const float fraction, Math::Transform committed) {
        if (!Active(current))
            return committed;
        if (tick < latestCommit_) {
            blending_ = false;
            return committed;
        }
        latestCommit_ = tick;
        if (!blending_)
            return committed;
        if (tick - start_ >= policy_.decayTicks || !(fraction >= 0 && fraction < 1) || !Math::IsFinite(committed.scale)) {
            blending_ = false;
            return committed;
        }
        const auto elapsed = static_cast<double>(tick - start_) + fraction;
        const float remaining = static_cast<float>(1.0 - elapsed / policy_.decayTicks);
        const auto position = committed.translation + offset_ * remaining;
        const auto orientation = (Math::Slerp(Math::Quaternion::Identity(), rotation_, remaining) * committed.rotation).TryNormalized();
        if (!Math::IsFinite(position) || orientation.HasError()) {
            blending_ = false;
            return committed;
        }
        committed.translation = position;
        committed.rotation = orientation.Value();
        return committed;
    }
}  // namespace Horo::Network
