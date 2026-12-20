#include "Horo/Network/ReplicationDormancy.h"

#include "Horo/Network/NetworkErrors.h"

#include <utility>

namespace Horo::Network {
    /** @copydoc ReplicationDormancy::Create */
    Result<ReplicationDormancy> ReplicationDormancy::Create(const NetworkProjectSettings &settings, const InterestQuery first,
                                                            const NetworkObjectId object, const ReplicationDormancyPolicy policy) {
        using Ledger = Result<ReplicationDormancy>;
        if (!first.session.IsValid() || !first.recipient.IsValid() || !first.generation || !object.IsValid() ||
            object.Epoch() != first.authority)
            return Ledger::Failure(MakeError(NetworkErrors::ReplicationWorldInvalid));
        if (!policy.activeInterval.IsValid() || !policy.distantInterval.IsValid() || !policy.sleepAfter.IsValid() ||
            policy.activeInterval > policy.distantInterval || policy.distantInterval > settings.Profile().maxEligibleStarvationTicks)
            return Ledger::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
        return Ledger::Success(ReplicationDormancy{first, object, policy});
    }

    /** @copydoc ReplicationDormancy::ReplicationDormancy */
    ReplicationDormancy::ReplicationDormancy(const InterestQuery first, const NetworkObjectId object,
                                             const ReplicationDormancyPolicy policy) noexcept
        : cut_(first), policy_(policy) {
        last_.authority.object = object;
    }

    /** @copydoc ReplicationDormancy::ReplicationDormancy */
    ReplicationDormancy::ReplicationDormancy(ReplicationDormancy &&other) noexcept
        : cut_(std::exchange(other.cut_, {})), policy_(other.policy_), last_(other.last_), state_(other.state_), sentTick_(other.sentTick_),
          pending_(other.pending_) {}

    /** @copydoc ReplicationDormancy::Current */
    bool ReplicationDormancy::Current(const InterestQuery cut, const ReplicationActivity &activity) const noexcept {
        auto expected = cut_;
        expected.tick = cut.tick;
        if (!cut_.generation || cut != expected || cut.tick < cut_.tick || (last_.descriptorGeneration && cut.tick == cut_.tick))
            return false;
        const auto &prior = last_.authority;
        const auto &role = activity.authority;
        if (role.session != cut.session || role.object != prior.object || role.revision < prior.revision ||
            (role.revision == prior.revision && role.autonomousOwner != prior.autonomousOwner))
            return false;
        if (activity.descriptorGeneration != last_.descriptorGeneration)
            return activity.descriptorGeneration > last_.descriptorGeneration;
        return role.schema == prior.schema && role.schemaVersion == prior.schemaVersion &&
               activity.publicationRevision >= last_.publicationRevision;
    }

    /** @copydoc ReplicationDormancy::WakeReason */
    ReplicationWake ReplicationDormancy::WakeReason(const ReplicationActivity &activity) const noexcept {
        using enum ReplicationWake;
        if (state_.frequency == ReplicationFrequency::Irrelevant)
            return Entry;
        if (activity.descriptorGeneration != last_.descriptorGeneration)
            return Descriptor;
        if (activity.authority.revision != last_.authority.revision)
            return Ownership;
        const bool changed = activity.publicationRevision != last_.publicationRevision;
        if (activity.required && !state_.required && (pending_ || changed))
            return Required;
        if (changed && state_.frequency == ReplicationFrequency::Dormant)
            return Changed;
        return None;
    }

    /** @copydoc ReplicationDormancy::UpdateEligible */
    void ReplicationDormancy::UpdateEligible(const ReplicationActivity &activity, const std::uint64_t tick) noexcept {
        const bool reduced = activity.proximity == ReplicationProximity::Distant && activity.authority.autonomousOwner != cut_.recipient;
        const auto interval = reduced ? policy_.distantInterval : policy_.activeInterval;
        const auto elapsed = tick - sentTick_;
        state_.wake = WakeReason(activity);
        const bool refresh = state_.wake == ReplicationWake::Entry || state_.wake == ReplicationWake::Ownership ||
                             state_.wake == ReplicationWake::Descriptor;
        pending_ = pending_ || refresh || activity.publicationRevision != last_.publicationRevision;
        state_.fullState = state_.fullState || refresh;
        state_.required = state_.required || refresh || (pending_ && activity.required);
        if (pending_ && !state_.eligibleSince && (state_.required || elapsed >= interval.value))
            state_.eligibleSince = tick;
        state_.frequency = reduced ? ReplicationFrequency::Reduced : ReplicationFrequency::Active;
        if (!pending_ && elapsed >= policy_.sleepAfter.value)
            state_.frequency = ReplicationFrequency::Dormant;
    }

    /** @copydoc ReplicationDormancy::Evaluate */
    Result<ReplicationDormancyDecision> ReplicationDormancy::Evaluate(const InterestQuery cut, const ReplicationActivity &activity) {
        using Decision = Result<ReplicationDormancyDecision>;
        if (!activity.authority.IsValid() || activity.authority.role != ReplicationExecutionRole::AuthorityServer ||
            !activity.descriptorGeneration || !activity.publicationRevision || activity.proximity > ReplicationProximity::Distant)
            return Decision::Failure(MakeError(NetworkErrors::ReplicationWorldInvalid));
        if (!Current(cut, activity))
            return Decision::Failure(MakeError(NetworkErrors::ReplicationWorldStale));

        const auto previous = state_.frequency;
        if (activity.proximity == ReplicationProximity::Irrelevant) {
            state_ = {};
            pending_ = false;
        } else {
            UpdateEligible(activity, cut.tick);
        }
        state_.previous = previous;
        last_ = activity;
        cut_ = cut;
        return Decision::Success(state_);
    }

    /** @copydoc ReplicationDormancy::CommitSent */
    Result<void> ReplicationDormancy::CommitSent(const InterestQuery cut, const ReplicationActivity &activity,
                                                 const ReplicationDecision &decision) {
        // Scheduler age saturates. Only the original eligibility tick identifies this uninterrupted wait.
        if (!cut_.generation || cut != cut_ || decision.cut != cut || activity != last_ || state_.eligibleSince != decision.eligibleSince ||
            decision.object != last_.authority.object)
            return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        if (decision.status != ReplicationSelection::Selected ||
            (decision.traffic != ReplicationTraffic::State && decision.traffic != ReplicationTraffic::Spawn))
            return Result<void>::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
        sentTick_ = cut.tick;
        pending_ = false;
        state_.eligibleSince.reset();
        state_.required = false;
        state_.fullState = false;
        return Result<void>::Success();
    }

    /** @copydoc ReplicationDormancy::Shutdown */
    void ReplicationDormancy::Shutdown() noexcept {
        cut_ = {};
        state_ = {};
        pending_ = false;
    }
}  // namespace Horo::Network
