#include "Horo/Network/RemotePresentationBuffer.h"

#include "Horo/Network/NetworkErrors.h"
#include "NetworkPresentationInternal.h"

#include <cmath>
#include <limits>

namespace Horo::Network {
    namespace {
        using Mode = RemotePresentationMode;

        /** @brief Reject clock changes and loss of timing confidence before reading retained data. */
        [[nodiscard]] bool UsableClock(const RemotePresentationScope &scope, const NetworkTickAlignmentSnapshot &clock) noexcept {
            return clock.hasMapping && clock.state == NetworkTickAlignmentState::Tracking &&
                   (clock.quality == NetworkTimingQuality::Tracking || clock.quality == NetworkTimingQuality::Holdover) &&
                   clock.connection == scope.connection && clock.session == scope.session && clock.clockEpoch == scope.clockEpoch;
        }

        /** @brief Work in double so opposite finite float endpoints cannot overflow during subtraction. */
        [[nodiscard]] std::optional<Math::Vec3> Position(const Math::Vec3 from, const Math::Vec3 to, const double alpha) noexcept {
            const auto x = std::lerp(double{from.x}, double{to.x}, alpha);
            const auto y = std::lerp(double{from.y}, double{to.y}, alpha);
            const auto z = std::lerp(double{from.z}, double{to.z}, alpha);
            constexpr auto limit = std::numeric_limits<float>::max();
            if (std::abs(x) > limit || std::abs(y) > limit || std::abs(z) > limit)
                return std::nullopt;
            return Math::Vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
        }

        /** @brief Blend only a bracketed target. Subtract integer ticks before converting to preserve sub-tick precision. */
        [[nodiscard]] RemotePresentationFrame Between(const RemotePoseSample &from, const RemotePoseSample &to, const std::uint64_t tick,
                                                      const float fraction, const std::uint32_t maximumGap) noexcept {
            const auto interval = to.simulationTick - from.simulationTick;
            if (interval > maximumGap)
                return {Mode::Gap, from.pose};
            const double alpha = (static_cast<double>(tick - from.simulationTick) + fraction) / static_cast<double>(interval);
            const auto position = Position(from.pose.translation, to.pose.translation, alpha);
            if (!position)
                return {Mode::Held, from.pose};
            const auto orientation = Math::Slerp(Detail::CanonicalForBlend(from.pose.rotation), Detail::CanonicalForBlend(to.pose.rotation),
                                                 static_cast<float>(alpha));
            return {Mode::Interpolated, RemotePose{*position, orientation}};
        }
    }  // namespace

    /** @copydoc RemotePresentationBuffer::Create */
    Result<RemotePresentationBuffer> RemotePresentationBuffer::Create(const RemotePresentationScope &scope,
                                                                      const RemotePresentationPolicy policy) {
        using Buffer = Result<RemotePresentationBuffer>;
        if (!scope.role.IsValid() || scope.role.role != ReplicationExecutionRole::SimulatedClient || !scope.scene.IsValid())
            return Buffer::Failure(MakeError(NetworkErrors::ReplicationRoleContextInvalid));
        if (!scope.connection.IsValid() || !scope.session.IsValid() || scope.clockEpoch == 0 || policy.capacity < 2 ||
            policy.capacity > MaximumRemotePoseSamples || policy.maximumGapTicks == 0)
            return Buffer::Failure(MakeError(NetworkErrors::NetworkClockInvalid));
        return Buffer::Success(RemotePresentationBuffer{scope, policy});
    }

    /** @copydoc RemotePresentationBuffer::RemotePresentationBuffer */
    RemotePresentationBuffer::RemotePresentationBuffer(const RemotePresentationScope &scope, const RemotePresentationPolicy policy) noexcept
        : scope_(scope), policy_(policy) {}

    /** @copydoc RemotePresentationBuffer::At */
    const RemotePoseSample &RemotePresentationBuffer::At(const std::size_t offset) const noexcept {
        return samples_[(first_ + offset) % policy_.capacity];
    }

    /** @copydoc RemotePresentationBuffer::Observe */
    RemoteSampleAdmission RemotePresentationBuffer::Observe(const RemotePresentationScope &scope, const RemotePoseSample &sample) {
        using enum RemoteSampleAdmission;
        if (closed_)
            return Closed;
        if (scope != scope_)
            return Stale;
        if (sample.simulationTick == 0 || sample.publicationRevision == 0 || !Math::IsFinite(sample.pose.translation))
            return Invalid;
        const auto rotation = sample.pose.rotation.TryNormalized();
        if (rotation.HasError())
            return Invalid;

        auto outcome = Accepted;
        if (count_ != 0) {
            const auto &last = At(count_ - 1);
            if (sample.publicationRevision <= last.publicationRevision || sample.simulationTick < last.simulationTick)
                return Stale;
            if (sample.discontinuity) {
                count_ = 0;
                outcome = Reset;
            } else if (sample.simulationTick == last.simulationTick) {
                --count_;
                outcome = Corrected;
            } else if (count_ == policy_.capacity) {
                first_ = (first_ + 1) % policy_.capacity;
                --count_;
                outcome = EvictedOldest;
            }
        }
        auto &slot = samples_[(first_ + count_) % policy_.capacity];
        slot = sample;
        slot.pose.rotation = rotation.Value();
        ++count_;
        return outcome;
    }

    /** @copydoc RemotePresentationBuffer::AfterLatest */
    RemotePresentationFrame RemotePresentationBuffer::AfterLatest(const std::uint64_t tick, const float fraction) const noexcept {
        const auto &last = At(count_ - 1);
        if (count_ < 2 || policy_.maximumExtrapolationTicks == 0)
            return {Mode::Held, last.pose};
        const auto &previous = At(count_ - 2);
        const auto interval = last.simulationTick - previous.simulationTick;
        if (interval > policy_.maximumGapTicks)
            return {Mode::Held, last.pose};

        const auto wholeTicks = tick - last.simulationTick;
        const auto horizon = policy_.maximumExtrapolationTicks;
        // A positive sub-tick fraction may round away when added to a whole-tick age.
        const bool held = wholeTicks > horizon || (wholeTicks == horizon && fraction > 0.0F);
        const double age = held ? horizon : static_cast<double>(wholeTicks) + fraction;
        // Start at the latest pose so adding a tiny normalized age to 1.0 cannot erase the motion.
        const double alpha = -age / static_cast<double>(interval);
        const auto position = Position(last.pose.translation, previous.pose.translation, alpha);
        if (!position)
            return {Mode::Held, last.pose};
        return {held ? Mode::Held : Mode::Extrapolated, RemotePose{*position, last.pose.rotation}};
    }

    /** @copydoc RemotePresentationBuffer::Present */
    RemotePresentationFrame RemotePresentationBuffer::Present(const RemotePresentationScope &scope,
                                                              const NetworkTickAlignmentSnapshot &clock,
                                                              const float fraction) const noexcept {
        if (closed_ || scope != scope_ || !UsableClock(scope_, clock) || !(fraction >= 0.0F && fraction < 1.0F))
            return {Mode::Unavailable, std::nullopt};
        if (count_ == 0)
            return {Mode::Empty, std::nullopt};
        if (clock.serverTick < policy_.delayTicks)
            return {Mode::BeforeHistory, std::nullopt};

        const auto tick = clock.serverTick - policy_.delayTicks;
        for (auto index = count_; index != 0; --index) {
            const auto &sample = At(index - 1);
            if (sample.simulationTick > tick)
                continue;
            if (sample.simulationTick == tick && fraction == 0.0F)
                return {Mode::Exact, sample.pose};
            if (index == count_)
                return AfterLatest(tick, fraction);
            return Between(sample, At(index), tick, fraction, policy_.maximumGapTicks);
        }
        return {Mode::BeforeHistory, std::nullopt};
    }

    /** @copydoc RemotePresentationBuffer::Shutdown */
    void RemotePresentationBuffer::Shutdown() noexcept {
        count_ = 0;
        closed_ = true;
    }
}  // namespace Horo::Network
