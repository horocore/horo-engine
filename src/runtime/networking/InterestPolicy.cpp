#include "Horo/Network/InterestPolicy.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>

namespace Horo::Network {
    namespace {
        /** @brief Reject stale, incomplete and oversized input before examining object facts. */
        InterestStatus Preflight(const InterestQuery &current, const InterestResult &spatial, const InterestPolicySnapshot &policy,
                                 const std::span<const ReplicationRoleBinding> authorities, const NetworkProjectProfileV1 &profile,
                                 const std::span<InterestRoute> scratch) noexcept {
            if (spatial.status != InterestStatus::Complete)
                return spatial.status;
            const auto candidates = profile.maxCandidatesPerConnectionPerTick;
            const auto relevant = profile.maxRelevantObjectsPerConnection;
            if (!current.session.IsValid() || !current.authority.IsValid() || !current.recipient.IsValid() || current.generation == 0 ||
                scratch.size() < relevant.value || authorities.size() != policy.facts.size())
                return InterestStatus::Invalid;
            if (current != policy.cut || current != spatial.cut)
                return InterestStatus::Stale;
            if (policy.facts.size() > candidates.value || spatial.objects.size() > candidates.value)
                return InterestStatus::CandidateLimit;
            return InterestStatus::Complete;
        }

        /** @brief Check one authoritative occurrence before looking at any positive routing evidence. */
        InterestStatus ValidateFact(const InterestQuery &cut, const InterestPolicyFact &fact, const ReplicationRoleBinding &authority,
                                    const std::uint64_t previousSlot) noexcept {
            if (!fact.object.IsValid() || fact.object.Slot() <= previousSlot || !fact.revision.IsValid() ||
                fact.access >= InterestAccess::Count || !authority.IsValidFor(ReplicationExecutionRole::AuthorityServer))
                return InterestStatus::Invalid;
            if (authority.session != cut.session || fact.object.Epoch() != cut.authority || authority.object != fact.object ||
                authority.revision != fact.revision)
                return InterestStatus::Stale;
            return InterestStatus::Complete;
        }

        /** @brief Choose one deterministic explanation for the union. No positive fact overrides a denied permission. */
        std::optional<InterestReason> Match(const InterestPolicySnapshot &policy, const InterestPolicyFact &fact,
                                            const ReplicationRoleBinding &authority, const bool spatial) noexcept {
            if (fact.access == InterestAccess::Denied)
                return std::nullopt;
            if (authority.autonomousOwner == policy.cut.recipient)
                return InterestReason::Owner;
            if (fact.access == InterestAccess::Included)
                return InterestReason::Explicit;
            if (fact.alwaysRelevant)
                return InterestReason::Always;
            if ((fact.groups.bits & policy.subscriptions.bits) != 0)
                return InterestReason::Group;
            if (spatial)
                return InterestReason::Spatial;
            return std::nullopt;
        }

        /** @brief Translate the actual policy decision without re-evaluating the recipient's permissions. */
        NetworkInterestOutcome Explain(InterestAccess access, std::optional<InterestReason> reason) noexcept {
            using enum NetworkInterestOutcome;
            if (!reason)
                return access == InterestAccess::Denied ? Denied : Outside;
            switch (*reason) {
                case InterestReason::Owner:
                    return Owner;
                case InterestReason::Explicit:
                    return Explicit;
                case InterestReason::Always:
                    return Always;
                case InterestReason::Group:
                    return Group;
                case InterestReason::Spatial:
                    return Spatial;
            }
            return Aggregate;
        }
    }  // namespace

    /** @copydoc ApplyInterestPolicy */
    InterestPolicyResult ApplyInterestPolicy(const InterestQuery current, const InterestResult &spatial,
                                             const InterestPolicySnapshot &policy,
                                             const std::span<const ReplicationRoleBinding> authorities,
                                             const NetworkProjectSettings &settings, const std::span<InterestRoute> scratch,
                                             const std::stop_token cancel, const NetworkObjectProbe *probe) noexcept {
        const auto &profile = settings.Profile();
        if (const auto admission = Preflight(current, spatial, policy, authorities, profile, scratch);
            admission != InterestStatus::Complete)
            return {admission};

        auto remaining = spatial.objects;
        const bool observing = probe && probe->session == current.session && probe->recipient == current.recipient;
        auto outcome = NetworkInterestOutcome::Aggregate;
        std::uint64_t previousSlot{};
        std::size_t count{};
        for (std::size_t index = 0; index < policy.facts.size(); ++index) {
            if (cancel.stop_requested())
                return {InterestStatus::Cancelled};
            const auto &fact = policy.facts[index];
            const auto &authority = authorities[index];
            const auto status = ValidateFact(current, fact, authority, previousSlot);
            if (status != InterestStatus::Complete)
                return {status};
            previousSlot = fact.object.Slot();

            const bool inside = !remaining.empty() && remaining.front() == fact.object;
            if (inside)
                remaining = remaining.subspan(1);
            const auto reason = Match(policy, fact, authority, inside);
            if (observing && probe->object == fact.object)
                outcome = Explain(fact.access, reason);
            if (!reason)
                continue;
            if (count == profile.maxRelevantObjectsPerConnection.value)
                return {InterestStatus::CandidateLimit};
            scratch[count++] = {authority, *reason, current};
        }
        if (cancel.stop_requested())
            return {InterestStatus::Cancelled};
        // Every spatial occurrence must match exactly once. Missing, reused or unsorted inputs cannot publish a route.
        if (!remaining.empty())
            return {InterestStatus::Stale};
        if (outcome != NetworkInterestOutcome::Aggregate)
            (void)probe->debugger.Observe(probe->source, NetworkInterestRecord{policy.facts.size(), count, 0, current.session,
                                                                               current.recipient, probe->object, current.tick, outcome});
        return {InterestStatus::Complete, current, scratch.first(count)};
    }

    /** @copydoc InterestPolicyResult::AllowsField */
    Result<bool> InterestPolicyResult::AllowsField(const InterestQuery current, const ReplicationRoleBinding &authority,
                                                   const ReplicationFieldDescriptor &field, const ReplicationRecordKind record,
                                                   const std::optional<ReplicationCustomConditionEvidence> custom) const {
        if (status != InterestStatus::Complete || !authority.IsValidFor(ReplicationExecutionRole::AuthorityServer))
            return Result<bool>::Failure(MakeError(NetworkErrors::ReplicationRoleContextInvalid));
        if (current != cut || authority.session != cut.session || authority.object.Epoch() != cut.authority)
            return Result<bool>::Failure(MakeError(NetworkErrors::ReplicationRoleTransitionStale));
        // A shorter selection may have overwritten the prefix, invalidating the sorted range.
        if (!routes.empty() && routes.front().cut != cut)
            return Result<bool>::Failure(MakeError(NetworkErrors::ReplicationRoleTransitionStale));
        const auto route = std::ranges::lower_bound(routes, authority.object.Slot(), {}, [](const InterestRoute &entry) {
            return entry.authority.object.Slot();
        });
        if (route == routes.end() || route->authority.object.Slot() != authority.object.Slot())
            return Result<bool>::Success(false);
        if (route->cut != cut || route->authority != authority)
            return Result<bool>::Failure(MakeError(NetworkErrors::ReplicationRoleTransitionStale));
        const auto recipient = authority.ProjectRecipient(cut.recipient);
        if (recipient.HasError())
            return Result<bool>::Failure(recipient.ErrorValue());
        return EvaluateReplicationCondition(field, recipient.Value(), record, custom);
    }
}  // namespace Horo::Network
