#include "Horo/WorldStreaming/StreamingSourcePlanner.h"
#include "StreamingSourcePlannerInternal.h"

#include <algorithm>

namespace Horo::WorldStreaming {
    using SourcePlanning::Failure;

    namespace {
        /** @brief Check canonical cell order and the last accepted generation for each reported cell. */
        Result<void> ValidateResidencyFacts(const StreamingSourcePlannerState &state, const StreamingSourceOwnerToken &source,
                                            std::span<const StreamingTravelResidencyFact> facts) {
            std::optional<StreamingCellId> previous;
            for (const auto &fact : facts) {
                if (!fact.fence.IsValid() || fact.state > StreamingCellState::Failed ||
                    (previous && !StreamingCellCanonicalLess{}(*previous, fact.fence.cell)))
                    return Failure<void>(WorldStreamingErrors::SourceDescriptorInvalid);
                if (fact.fence.partition != source.partition || fact.fence.epoch != source.epoch)
                    return Failure<void>(WorldStreamingErrors::PartitionRegistryStale);
                const auto membership = state.partition.Find(fact.fence.cell);
                if (membership.HasError())
                    return Result<void>::Failure(membership.ErrorValue());
                if (fact.fence.generation.Value() < state.lookup[membership.Value().slot].latestResidencyGeneration)
                    return Failure<void>(WorldStreamingErrors::PartitionRegistryStale);
                previous = fact.fence.cell;
            }
            return Result<void>::Success();
        }

        /** @brief Validates one bounded canonical projection before reading destination facts. */
        Result<void> ValidateEvidence(const StreamingSourcePlannerState &state, const StreamingSourceOwnerToken &source,
                                      const StreamingTravelResidencyEvidence &evidence, const std::uint64_t serviceTimeMilliseconds,
                                      const std::uint64_t maximumEvidenceAgeMilliseconds) {
            if (evidence.partition != state.partition.Binding())
                return Failure<void>(WorldStreamingErrors::PartitionRegistryStale);
            if (evidence.revision == 0 || maximumEvidenceAgeMilliseconds == 0 || evidence.cells.size() > state.config.limits.cells)
                return Failure<void>(WorldStreamingErrors::SourceDescriptorInvalid);
            if (evidence.revision < state.latestResidencyRevision)
                return Failure<void>(WorldStreamingErrors::PartitionRegistryStale);
            // Service and travel polling share one clock for plan expiry.
            if (serviceTimeMilliseconds < state.lastServiceTime || evidence.sampledAtServiceMilliseconds > serviceTimeMilliseconds ||
                serviceTimeMilliseconds - evidence.sampledAtServiceMilliseconds > maximumEvidenceAgeMilliseconds)
                return Failure<void>(WorldStreamingErrors::PartitionRegistryStale);
            return ValidateResidencyFacts(state, source, evidence.cells);
        }

        /** @brief Rank actual cell outcomes from least to most restrictive for the entire destination. */
        enum class DestinationState : std::uint8_t {
            Ready,
            AwaitingActivation,
            Missing,
            Failed
        };

        /** @brief Read one exact cell from the already validated, canonical authority projection. */
        DestinationState InspectCell(std::span<const StreamingTravelResidencyFact> facts, StreamingCellId cell,
                                     StreamingDesiredResidency requested) {
            const auto fact =
                std::ranges::lower_bound(facts, cell, StreamingCellCanonicalLess{}, [](const StreamingTravelResidencyFact &value) {
                return value.fence.cell;
            });
            if (fact == facts.end() || fact->fence.cell != cell)
                return DestinationState::Missing;
            switch (fact->state) {
                case StreamingCellState::Failed:
                    return DestinationState::Failed;
                case StreamingCellState::Active:
                    return DestinationState::Ready;
                case StreamingCellState::Resident:
                    return requested == StreamingDesiredResidency::Loaded ? DestinationState::Ready : DestinationState::AwaitingActivation;
                default:
                    return DestinationState::Missing;
            }
        }

        /** @brief Reduce only actual destinations. Predicted neighbours cannot grant or block travel. */
        std::optional<DestinationState> InspectDestination(const StreamingSourcePlannerState &state,
                                                           const StreamingSourceOwnerToken &source, const StreamingSourceRequest &request,
                                                           const StreamingTravelResidencyEvidence &evidence, std::uint64_t now) {
            const auto &plan = state.publication;
            if (plan.publishedRevision != state.revision || now < plan.publishedTime ||
                now - plan.publishedTime > state.config.limits.maximumPlanAgeMilliseconds)
                return DestinationState::Missing;
            std::optional<DestinationState> result;
            for (const auto &row : state.publishedContributions) {
                if (row.predicted || row.source.owner != source || row.source.revision != request.revision)
                    continue;
                const auto cell = InspectCell(evidence.cells, row.cell.cell, request.residency);
                if (cell == DestinationState::Failed)
                    return cell;
                result = std::max(result.value_or(DestinationState::Ready), cell);
            }
            return result;
        }

        /** @brief Advance cell generations, publication and clock together only after destination validation succeeds. */
        void CommitResidencyEvidence(StreamingSourcePlannerState &state, const StreamingTravelResidencyEvidence &evidence,
                                     const std::uint64_t serviceTimeMilliseconds) {
            for (const auto &fact : evidence.cells) {
                const auto slot = state.partition.Find(fact.fence.cell).Value().slot;
                state.lookup[slot].latestResidencyGeneration = fact.fence.generation.Value();
            }
            state.latestResidencyRevision = evidence.revision;
            state.lastServiceTime = serviceTimeMilliseconds;
        }

        /** @brief A deadline changes only incomplete outcomes, never actual success or failure. */
        StreamingTravelReadiness TravelOutcome(DestinationState state, bool expired) noexcept {
            using enum StreamingTravelReadiness;
            if (state == DestinationState::Ready)
                return Ready;
            if (state == DestinationState::Failed)
                return Failed;
            if (!expired)
                return Pending;
            return state == DestinationState::AwaitingActivation ? Degraded : TimedOut;
        }
    }  // namespace

    /** @copydoc StreamingSourcePlanner::PollTravel */
    Result<StreamingTravelReadiness> StreamingSourcePlanner::PollTravel(const StreamingSourceRegistration &registration,
                                                                        const StreamingSourceRevision revision,
                                                                        const StreamingTravelResidencyEvidence &evidence,
                                                                        const std::uint64_t serviceTimeMilliseconds,
                                                                        const std::uint64_t maximumEvidenceAgeMilliseconds,
                                                                        const std::optional<std::uint64_t> deadlineMilliseconds) const {
        if (registration.state_.get() != state_.get())
            return Failure<StreamingTravelReadiness>(WorldStreamingErrors::SourceOwnerStale);
        const auto &source = registration.Owner();
        if (const auto valid = state_->ValidateOwner(source); valid.HasError())
            return Result<StreamingTravelReadiness>::Failure(valid.ErrorValue());
        const auto &request = *state_->sources[source.slot].request;
        if (request.revision != revision)
            return Failure<StreamingTravelReadiness>(WorldStreamingErrors::SourceRevisionStale);
        if (request.intent != StreamingSourceIntent::Preload)
            return Failure<StreamingTravelReadiness>(WorldStreamingErrors::SourceIntentUnsupported);
        if (const auto valid = ValidateEvidence(*state_, source, evidence, serviceTimeMilliseconds, maximumEvidenceAgeMilliseconds);
            valid.HasError())
            return Result<StreamingTravelReadiness>::Failure(valid.ErrorValue());
        if (!state_->Selected(request) || request.residency == StreamingDesiredResidency::Unloaded)
            return Failure<StreamingTravelReadiness>(WorldStreamingErrors::PartitionRegistryUnavailable);
        const auto destination = InspectDestination(*state_, source, request, evidence, serviceTimeMilliseconds);
        if (!destination)
            return Failure<StreamingTravelReadiness>(WorldStreamingErrors::PartitionRegistryUnavailable);

        CommitResidencyEvidence(*state_, evidence, serviceTimeMilliseconds);
        const bool expired = deadlineMilliseconds && serviceTimeMilliseconds >= *deadlineMilliseconds;
        return Result<StreamingTravelReadiness>::Success(TravelOutcome(*destination, expired));
    }
}  // namespace Horo::WorldStreaming
