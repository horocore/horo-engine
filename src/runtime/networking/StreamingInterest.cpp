#include "Horo/Network/StreamingInterest.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>
#include <functional>

namespace Horo::Network {
    namespace {
        using namespace Horo::WorldStreaming;
        using Prepared = Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>;

        /** @brief Rejects even partial aliasing before a compacted result can overwrite a pinned route. */
        bool Overlaps(std::span<const InterestRoute> baseline, std::span<InterestRoute> scratch) noexcept {
            if (baseline.empty() || scratch.empty())
                return false;
            const std::less<const InterestRoute *> before;
            return before(baseline.data(), scratch.data() + scratch.size()) && before(scratch.data(), baseline.data() + baseline.size());
        }

        /** @brief Bounds every remote span before traversal and validates the exact network cut. */
        InterestStatus Preflight(const InterestPolicyResult &baseline, const ReplicationWorldCaptureRead &mapping,
                                 const StreamingInterestView &view, const NetworkProjectProfileV1 &profile,
                                 std::span<InterestRoute> scratch) {
            if (baseline.status != InterestStatus::Complete)
                return baseline.status;
            if (Overlaps(baseline.routes, scratch) || !view.authority.IsValid() || !view.peer.IsValid() || !view.cut.recipient.IsValid() ||
                !view.cut.generation || view.locations.size() != baseline.routes.size() || view.expected.size() != baseline.routes.size())
                return InterestStatus::Invalid;
            if (view.lifecycle != NetworkStreamingAuthorityLifecycle::Active || !mapping.IsCurrent())
                return InterestStatus::Revoked;
            const auto &world = mapping.Descriptor();
            if (view.cut != baseline.cut || view.cut.session != world.session || view.cut.authority != world.authority ||
                view.cut.tick != mapping.SimulationTick() || view.mappingRevision != mapping.MappingRevision())
                return InterestStatus::Stale;
            if (view.cells.size() > NetworkStreamingAuthorityConfig::MaximumTrackedCells ||
                view.cells.size() > profile.maxCandidatesPerConnectionPerTick.value)
                return InterestStatus::WorkLimit;
            if (baseline.routes.size() > profile.maxRelevantObjectsPerConnection.value || baseline.routes.size() > scratch.size())
                return InterestStatus::CandidateLimit;
            return InterestStatus::Complete;
        }

        /** @brief All active or resident proofs must belong to one peer mount, independent of the server epoch. */
        InterestStatus ValidateProof(const NetworkStreamingAuthorityRecord &row, PartitionEpoch &peerEpoch) {
            using enum NetworkStreamingServerIntent;
            if (row.readiness != NetworkStreamingClientReadiness::Ready) {
                if (row.readiness > NetworkStreamingClientReadiness::Failed || row.localFence || row.localState)
                    return InterestStatus::Invalid;
                return InterestStatus::Complete;
            }
            if (!row.localFence || !row.localFence->IsValid() || row.command.intent == Release)
                return InterestStatus::Invalid;
            const auto &fence = *row.localFence;
            if (fence.partition != row.command.partition || fence.cell != row.command.cell ||
                (peerEpoch.IsValid() && fence.epoch != peerEpoch))
                return InterestStatus::Stale;
            const bool resident = row.command.intent == RequireLoaded && row.localState == StreamingCellState::Resident;
            if (!resident && row.localState != StreamingCellState::Active)
                return InterestStatus::Invalid;
            peerEpoch = fence.epoch;
            return InterestStatus::Complete;
        }

        /** @brief Rejects ambiguous lookup keys or a snapshot borrowed from a different peer. */
        InterestStatus ValidateCells(const StreamingInterestView &view, const std::stop_token &cancel) {
            PartitionEpoch peerEpoch{};
            const StreamingCellId *previous{};
            for (const auto &row : view.cells) {
                if (cancel.stop_requested())
                    return InterestStatus::Cancelled;
                const auto &command = row.command;
                if (!command.IsValid() || (previous && !StreamingCellCanonicalLess{}(*previous, command.cell)))
                    return InterestStatus::Invalid;
                if (command.session != view.peer || command.partition != view.authority.partition)
                    return InterestStatus::Stale;
                if (const auto proof = ValidateProof(row, peerEpoch); proof != InterestStatus::Complete)
                    return proof;
                previous = &command.cell;
            }
            return InterestStatus::Complete;
        }

        /** @brief A matching peer-local active proof is required for dependent gameplay traffic. */
        bool Available(const StreamingInterestView &view, const StreamingCellId &cell, NetworkStreamingCommandSequence expected) {
            const auto row =
                std::ranges::lower_bound(view.cells, cell, StreamingCellCanonicalLess{}, [](const NetworkStreamingAuthorityRecord &record) {
                return record.command.cell;
            });
            return row != view.cells.end() && row->command.cell == cell && row->command.sequence == expected &&
                   row->command.intent == NetworkStreamingServerIntent::RequireActive &&
                   row->readiness == NetworkStreamingClientReadiness::Ready;
        }

        /** @brief Matches the policy route to its current authority occurrence and declared schema. */
        bool Mapped(const ReplicationWorldCaptureRead &mapping, const ReplicationRoleBinding &role,
                    const StreamingObjectLocation &location) {
            if (role.object != location.object || role.session != mapping.Descriptor().session ||
                role.role != ReplicationExecutionRole::AuthorityServer || !role.IsValid())
                return false;
            const auto entry = mapping.Resolve(role.object);
            return entry.HasValue() && entry.Value().provenance.schema == role.schema &&
                   entry.Value().provenance.schemaVersion == role.schemaVersion;
        }
    }  // namespace

    /** @copydoc FilterStreamingInterest */
    InterestPolicyResult FilterStreamingInterest(const InterestPolicyResult &baseline, const ReplicationWorldCaptureRead &mapping,
                                                 const StreamingInterestView &view, const NetworkProjectSettings &settings,
                                                 std::span<InterestRoute> scratch, const std::stop_token cancel) {
        if (const auto status = Preflight(baseline, mapping, view, settings.Profile(), scratch); status != InterestStatus::Complete)
            return {status};
        if (const auto status = ValidateCells(view, cancel); status != InterestStatus::Complete)
            return {status};
        std::size_t count{};
        std::uint64_t previous{};
        for (std::size_t i = 0; i < baseline.routes.size(); ++i) {
            if (cancel.stop_requested())
                return {InterestStatus::Cancelled};
            const auto &route = baseline.routes[i];
            const auto &location = view.locations[i];
            if (route.cut != view.cut || location.object.Slot() <= previous || !Mapped(mapping, route.authority, location))
                return {InterestStatus::Stale};
            previous = location.object.Slot();
            if (location.source) {
                const auto &source = *location.source;
                if (!source.IsValid() || source.partition != view.authority.partition || source.epoch != view.authority.epoch)
                    return {InterestStatus::Stale};
                if (!Available(view, source.cell, view.expected[i]))
                    continue;
            } else if (view.expected[i].IsValid()) {
                return {InterestStatus::Invalid};
            }
            scratch[count++] = route;
        }
        if (cancel.stop_requested())
            return {InterestStatus::Cancelled};
        if (!mapping.IsCurrent())
            return {InterestStatus::Revoked};
        return {InterestStatus::Complete, view.cut, scratch.first(count)};
    }

    namespace {
        /** @brief Validates the complete post-handoff cut so omission cannot strand a live mapping. */
        Result<void> ValidateLocations(const StreamingCellRetirement &retirement, const ReplicationWorldReadLease &lease,
                                       const CancellationToken &cancel) {
            const auto entries = lease.Mapping().Entries();
            if (lease.MappingRevision() != retirement.mappingRevision || entries.size() != retirement.locations.size())
                return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
            std::size_t count{};
            for (std::size_t i = 0; i < entries.size(); ++i) {
                if (cancel.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldCancelled));
                const auto &location = retirement.locations[i];
                if (entries[i].object != location.object)
                    return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
                if (!location.source)
                    continue;
                const auto &source = *location.source;
                if (!source.IsValid() || source.partition != retirement.source.partition || source.epoch != retirement.source.epoch)
                    return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
                if (source == retirement.source)
                    ++count;
            }
            if (count != retirement.destroyed.size())
                return Result<void>::Failure(MakeError(NetworkErrors::NetworkObjectMappingConflict));
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc PrepareStreamingRetirement */
    Prepared PrepareStreamingRetirement(const ReplicationWorldLifecycle &world, const ReplicationWorldWorkRequest &work,
                                        const StreamingCellRetirement &retirement, std::span<NetworkObjectId> scratch) {
        if (!retirement.source.IsValid() || retirement.destroyed.empty())
            return Prepared::Failure(MakeError(NetworkErrors::ReplicationWorldInvalid));
        if (work.phase != Runtime::RuntimePhase::CommitDeferredLifecycleChanges)
            return Prepared::Failure(MakeError(NetworkErrors::ReplicationWorldPhaseInvalid));
        if (retirement.destroyed.size() > scratch.size() || retirement.destroyed.size() > world.CommittedObjectCount())
            return Prepared::Failure(MakeError(NetworkErrors::ReplicationWorldCapacityExceeded));
        const auto lease = world.AcquireFor(work, ReplicationWorldCapability::PublishAuthority);
        if (lease.HasError())
            return Prepared::Failure(lease.ErrorValue());
        if (const auto valid = ValidateLocations(retirement, lease.Value(), work.cancellation); valid.HasError())
            return Prepared::Failure(valid.ErrorValue());
        // Scene order may differ from slot order. The mapping owner rejects repeated removals transactionally.
        for (std::size_t i = 0; i < retirement.destroyed.size(); ++i) {
            if (work.cancellation.IsCancellationRequested())
                return Prepared::Failure(MakeError(NetworkErrors::ReplicationWorldCancelled));
            const auto found = world.FindAuthorityObject(retirement.destroyed[i], work.session);
            if (found.HasError())
                return Prepared::Failure(found.ErrorValue());
            const auto location = std::ranges::lower_bound(retirement.locations, found.Value(), {}, &StreamingObjectLocation::object);
            if (location == retirement.locations.end() || location->object != found.Value() || location->source != retirement.source)
                return Prepared::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
            scratch[i] = found.Value();
        }
        return world.PrepareObjectBatch(work, {}, scratch.first(retirement.destroyed.size()));
    }
}  // namespace Horo::Network
