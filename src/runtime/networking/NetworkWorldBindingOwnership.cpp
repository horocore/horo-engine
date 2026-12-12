#include "Horo/Network/ReplicationScheduler.h"
#include "NetworkAdmissionWire.h"
#include "NetworkWorldBindingState.h"

#include <algorithm>
#include <limits>

namespace Horo::Network {
    namespace {
        /** @brief Wire v1 binds a single occurrence to the exact predecessor and full projection, not a new Spawn. */
        constexpr std::uint32_t Proposal = 0x484F0100;
        constexpr std::size_t ReceiptFlag = 3;

        Result<void> RejectChange() {
            return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        }

        /** @brief Encodes the expected packet locally so the inbound path compares all fields, including absent owners. */
        bool EncodeBarrier(OwnershipBarrier &out, NetworkInitialStateStamp initial, std::uint64_t prior, std::uint64_t tick,
                           const ReplicationInitialOwnership &previous, const NetworkOwnershipChange &change) {
            const auto &next = change.successor;
            AdmissionWire::Writer writer{out};
            return writer.Number(Proposal, 4) && writer.Number(initial.session.Value(), 8) && writer.Number(initial.authority.Value(), 8) &&
                   writer.Number(initial.tick, 8) && writer.Number(prior, 8) && writer.Number(tick, 8) &&
                   writer.Number(change.recipient.Value(), 8) && writer.Number(change.descriptorGeneration, 8) &&
                   writer.Number(next.object.Slot(), 8) && writer.Number(next.object.Generation(), 4) &&
                   writer.Number(previous.revision.Value(), 8) &&
                   writer.Number(previous.autonomousOwner.value_or(NetworkPeerId{}).Value(), 8) &&
                   writer.Number(next.revision.Value(), 8) && writer.Number(next.autonomousOwner.value_or(NetworkPeerId{}).Value(), 8) &&
                   writer.Written().size() == out.size();
        }
    }  // namespace

    /** @copydoc NetworkWorldBindingController::CurrentClientOwnership */
    Result<ReplicationInitialOwnership> NetworkWorldBindingController::CurrentClientOwnership(Runtime::SceneRuntimeId scene,
                                                                                              NetworkSessionGeneration session,
                                                                                              NetworkObjectId object) const {
        using Outcome = Result<ReplicationInitialOwnership>;
        if (auto owner = impl_->CheckOwner(); owner.HasError())
            return Outcome::Failure(owner.ErrorValue());
        if (impl_->detached || !impl_->setup.policy.stateUpdates || !impl_->setup.policy.stateUpdates->ownershipFeature.IsValid())
            return Outcome::Failure(MakeError(NetworkErrors::NetworkModeUnavailable));
        if (auto live = impl_->worlds.ResolveClientObject(scene, session, object); live.HasError())
            return Outcome::Failure(live.ErrorValue());
        for (const auto &peer : impl_->peers) {
            if (!peer.lifecycle || peer.sendsWorld || peer.initial.stamp.session != session || peer.initial.clientScene != scene)
                continue;
            if (auto active = impl_->ValidatePeer(*peer.lifecycle, peer.generation, impl_->nowTick); active.HasError())
                return Outcome::Failure(active.ErrorValue());
            if (!impl_->InitialConfirmed(peer) || !peer.initialUpdateCohort)
                return Outcome::Failure(MakeError(NetworkErrors::ReplicationInitialStatePending));
            const auto &rows = peer.initialUpdateCohort->ownership;
            const auto row = std::ranges::lower_bound(rows, object, {}, &ReplicationInitialOwnership::object);
            if (row != rows.end() && row->object == object)
                return Outcome::Success(*row);
        }
        return Outcome::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
    }

    /** @copydoc NetworkWorldBindingController::Impl::MatchesCohort */
    bool NetworkWorldBindingController::Impl::MatchesCohort(const Peer &peer, const NetworkInitialUpdateCohort &cohort,
                                                            const NetworkInitialStateTarget &updates) {
        const auto &receiver = *updates.receiver;
        const auto &grant = receiver.authority_;
        const auto now = std::max(nowTick, peer.handoff ? peer.handoff->received : peer.initial.receivedTick);
        if (receiver.initial_ || receiver.busy_ || receiver.owner_.lock() != updates.owner ||
            &receiver.world_ != worlds.InitialReceiver(peer.initial.stamp.session, cohort.ownership.size()))
            return false;
        if (receiver.stopped_ || receiver.HasPendingUpdates() || receiver.objects_.size() != cohort.ownership.size() ||
            grant.session != peer.lifecycle || grant.connection != peer.connection || grant.generation != peer.generation ||
            grant.networkSession != peer.initial.stamp.session || grant.epoch != peer.initial.stamp.authority ||
            grant.scene != peer.initial.clientScene || grant.localRecipient != cohort.recipient ||
            grant.message != setup.policy.stateUpdates->snapshot.id || grant.protocol != setup.policy.stateUpdates->snapshot.protocol)
            return false;
        const auto lease = receiver.Admit(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, now, {});
        if (lease.HasError() || !lease.Value().HasCurrentMapping())
            return false;
        const auto entries = lease.Value().Mapping().Entries();
        if (entries.size() != cohort.ownership.size())
            return false;
        for (const auto &row : receiver.objects_) {
            const auto found = std::ranges::lower_bound(cohort.ownership, row.mapping.object, {}, &ReplicationInitialOwnership::object);
            if (found == cohort.ownership.end() || found->object != row.mapping.object || row.retired || !row.codec || row.baseline ||
                row.codec->DescriptorGeneration() != cohort.descriptorGeneration ||
                row.codec->RecordKind() != ReplicationRecordKind::Update)
                return false;
            const auto index = static_cast<std::size_t>(found - cohort.ownership.begin());
            if (entries[index] != row.mapping || !row.role || !row.role->IsCurrent(row.codec->Recipient()))
                return false;
            const auto expected = ProjectInitialReplicationRole(*found, row.mapping, grant.networkSession, cohort.recipient);
            if (expected.HasError() || row.codec->Recipient() != expected.Value())
                return false;
        }
        return true;
    }

    /** @copydoc NetworkWorldBindingController::Impl::SeedClientCohort */
    Result<void> NetworkWorldBindingController::Impl::SeedClientCohort(Peer &peer, std::span<const ReplicationInitialOwnership> rows,
                                                                       const NetworkInitialStateTarget &updates) {
        peer.lastUpdateTick = peer.ownershipTick = 0;
        peer.initialUpdateCohort.reset();
        if (!setup.policy.stateUpdates || !setup.policy.stateUpdates->ownershipFeature.IsValid() || rows.empty())
            return Result<void>::Success();
        if (!updates.receiver || updates.receiver->objects_.empty() || !updates.receiver->objects_.front().codec)
            return RejectChange();
        try {
            auto cohort = std::make_shared<NetworkInitialUpdateCohort>();
            cohort->ownership.assign(rows.begin(), rows.end());
            cohort->recipient = peer.initial.recipient;
            cohort->descriptorGeneration = updates.receiver->objects_.front().codec->DescriptorGeneration();
            if (!MatchesCohort(peer, *cohort, updates))
                return RejectChange();
            peer.initialUpdateCohort = std::move(cohort);
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldCapacityExceeded));
        }
    }

    /** @copydoc NetworkWorldBindingController::Impl::StageHandoff */
    Result<void> NetworkWorldBindingController::Impl::StageHandoff(Peer &peer, const NetworkOwnershipChange &change, std::uint64_t tick,
                                                                   std::uint64_t now, std::span<const std::byte> received) {
        const auto &cohort = peer.initialUpdateCohort;
        const auto &next = change.successor;
        if (!setup.policy.stateUpdates || !setup.policy.stateUpdates->ownershipFeature.IsValid() || !InitialConfirmed(peer) || !cohort ||
            cohort->recipient != change.recipient || cohort->descriptorGeneration != change.descriptorGeneration ||
            tick <= std::max({peer.lastUpdateTick, peer.initial.stamp.tick, peer.ownershipTick}) ||
            (next.autonomousOwner && !next.autonomousOwner->IsValid()) || next.object.Epoch() != peer.initial.stamp.authority ||
            now > std::numeric_limits<std::uint64_t>::max() - setup.maximumPendingTicks)
            return RejectChange();
        const auto row = std::ranges::lower_bound(cohort->ownership, next.object, {}, &ReplicationInitialOwnership::object);
        if (row == cohort->ownership.end() || row->object != next.object || row->revision >= next.revision)
            return RejectChange();
        Peer::Handoff pending;
        if (!EncodeBarrier(pending.wire, peer.initial.stamp, peer.ownershipTick, tick, *row, change) ||
            (!peer.sendsWorld && !std::ranges::equal(pending.wire, received)))
            return RejectChange();
        try {
            auto candidate = std::make_shared<NetworkInitialUpdateCohort>(*cohort);
            candidate->ownership[static_cast<std::size_t>(row - cohort->ownership.begin())] = next;
            pending.next = std::move(candidate);
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldCapacityExceeded));
        }
        if (peer.updateWindow)
            peer.updateWindow->Revoke(next.object);
        pending.tick = tick;
        pending.deadline = now + setup.maximumPendingTicks;
        pending.received = now;
        peer.handoff.emplace(std::move(pending));
        return Result<void>::Success();
    }

    /** @copydoc NetworkWorldBindingController::Impl::AcceptHandoff */
    Result<void> NetworkWorldBindingController::Impl::AcceptHandoff(Peer &peer, std::span<const std::byte> payload,
                                                                    const InboundMessageContext &context) {
        if (!setup.policy.stateUpdates || !setup.policy.stateUpdates->ownershipFeature.IsValid() || payload.size() != OwnershipBarrierBytes)
            return RejectChange();
        if (peer.sendsWorld) {
            if (!peer.handoff || !peer.handoff->sent || std::max(nowTick, context.ownerTick) >= peer.handoff->deadline)
                return RejectChange();
            auto expected = peer.handoff->wire;
            expected[ReceiptFlag] = std::byte{1};
            if (!std::ranges::equal(expected, payload))
                return RejectChange();
            peer.ownershipTick = peer.lastUpdateTick = peer.handoff->tick;
            peer.initialUpdateCohort = std::move(peer.handoff->next);
            peer.handoff.reset();
            return Result<void>::Success();
        }
        if (!peer.initialUpdateCohort ||
            worlds.AuthorizeInitial(peer.initial.stamp.session, peer.initial.stamp.authority, context).HasError())
            return RejectChange();
        // All other fields must byte-match the local occurrence and confirmed cohort in StageHandoff.
        AdmissionWire::Reader reader{payload};
        std::span<const std::byte> matched;
        std::uint64_t tick{}, slot{}, revision{}, owner{};
        std::uint32_t generation{};
        constexpr std::size_t scope = 4 + 4 * sizeof(std::uint64_t);
        constexpr std::size_t pair = 2 * sizeof(std::uint64_t);
        if (!reader.Borrow(scope, matched) || !reader.Number(tick, 8) || !reader.Borrow(pair, matched) || !reader.Number(slot, 8) ||
            !reader.Number(generation, 4) || !reader.Borrow(pair, matched) || !reader.Number(revision, 8) || !reader.Number(owner, 8) ||
            !reader.Done())
            return RejectChange();
        const auto id = NetworkObjectId::Create(peer.initial.stamp.authority, slot, generation);
        const auto role = ReplicationRoleRevision::Create(revision);
        if (id.HasError() || role.HasError())
            return RejectChange();
        NetworkOwnershipChange change{peer.initial.recipient,
                                      peer.initialUpdateCohort->descriptorGeneration,
                                      {id.Value(), role.Value(), {}}};
        if (owner) {
            const auto successor = NetworkPeerId::Create(owner);
            if (successor.HasError())
                return RejectChange();
            change.successor.autonomousOwner = successor.Value();
        }
        auto result = StageHandoff(peer, change, tick, context.ownerTick, payload);
        if (result.HasValue())
            peer.handoff->delivery = context.cancellation;
        return result;
    }

    /** @copydoc NetworkWorldBindingController::Impl::ApplyHandoff */
    Result<void> NetworkWorldBindingController::Impl::ApplyHandoff(Peer &peer, const CancellationToken &cancellation) {
        if (peer.handoff->applied)
            return Result<void>::Success();
        const auto now = std::max(nowTick, peer.handoff->received);
        const auto next = peer.handoff->next;
        const auto session = peer.initial.stamp.session;
        auto *world = worlds.InitialReceiver(session, next->ownership.size());
        if (!world || world->CommittedObjectCount() != next->ownership.size() || now >= peer.handoff->deadline ||
            cancellation.IsCancellationRequested() || peer.handoff->delivery.IsCancellationRequested())
            return RejectChange();
        const auto authority = InitialAuthority(peer, peer.initial);
        auto updates = PrepareStateUpdates(authority, *world, next->ownership, now);
        if (updates.HasError())
            return Result<void>::Failure(updates.ErrorValue());
        auto replacement = std::move(updates).Value();
        if (!peer.handoff || peer.handoff->delivery.IsCancellationRequested() || cancellation.IsCancellationRequested() ||
            ValidatePeer(*peer.lifecycle, peer.generation, now).HasError() || !MatchesCohort(peer, *next, replacement) ||
            !worlds.ReplaceUpdates(session, replacement) || detached || stopped)
            return RejectChange();
        peer.initialUpdateCohort = next;
        peer.ownershipTick = peer.lastUpdateTick = peer.handoff->tick;
        peer.handoff->applied = true;
        peer.handoff->wire[ReceiptFlag] = std::byte{1};
        return Result<void>::Success();
    }
}  // namespace Horo::Network
