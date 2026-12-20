#include "Horo/Network/NetworkErrors.h"
#include "RpcGameplayDispatchState.h"

#include <algorithm>
#include <limits>
#include <new>
#include <ranges>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace Horo::Network {
    using Detail::DispatchFlagGuard;

    namespace {
        /** @brief Resolves a grant only against its exact world, entity generation and schema. */
        Result<Runtime::EntityRef> ResolveRole(const ReplicationWorldReadLease &world, const ReplicationRoleBinding &role,
                                               const NetworkObjectId target) {
            using Outcome = Result<Runtime::EntityRef>;
            const auto &active = world.Descriptor();
            if (active.authority != target.Epoch() || role.session != active.session || role.object != target ||
                !role.IsValidFor(active.role))
                return Outcome::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
            const auto entries = world.Mapping().Entries();
            const auto mapped = std::ranges::find(entries, target, &NetworkObjectMappingEntry::object);
            if (mapped == entries.end() || role.schema != mapped->provenance.schema ||
                role.schemaVersion != mapped->provenance.schemaVersion)
                return Outcome::Failure(MakeError(NetworkErrors::NetworkObjectMappingUnknown));
            return Outcome::Success(mapped->entity);
        }

        /** @brief Distinguishes server-owned objects from a specific autonomous peer. */
        std::optional<NetworkPeerId> OwnerOf(const std::optional<ReplicationOwnershipPeer> &peer) noexcept {
            return peer ? std::optional{peer->identity} : std::nullopt;
        }

        /** @brief Computes the unique next grant only for an exact, replaceable server publication. */
        Result<ReplicationRoleBinding> PrepareOwnershipTransfer(const ReplicationOwnershipTransfer &transfer,
                                                                const ReplicationRoleState &role) {
            using Outcome = Result<ReplicationRoleBinding>;
            const auto &expected = transfer.expected;
            const auto successor = OwnerOf(transfer.successor);
            if (!expected.IsValidFor(ReplicationExecutionRole::AuthorityServer) || expected.autonomousOwner != OwnerOf(transfer.previous) ||
                expected.autonomousOwner == successor)
                return Outcome::Failure(MakeError(NetworkErrors::ReplicationRoleContextInvalid));
            const auto current = role.Snapshot();
            if (current.HasError())
                return Outcome::Failure(current.ErrorValue());
            if (current.Value() != expected || expected.revision.Value() == std::numeric_limits<std::uint64_t>::max())
                return Outcome::Failure(MakeError(NetworkErrors::ReplicationRoleTransitionStale));
            auto next = expected;
            next.autonomousOwner = successor;
            next.revision = ReplicationRoleRevision::Create(expected.revision.Value() + 1).Value();
            return Outcome::Success(next);
        }

        /** @brief Contains arbitrary module exceptions and preserves legitimate Gameplay failure causes. */
        Result<void> InvokeGameplay(IRpcGameplayHandler &handler, const RpcGameplayContext &context,
                                    const std::span<const ReplicationRuntimeValue> values) {
            try {
                auto executed = handler.Execute(context, values);
                if (executed.HasError())
                    return Result<void>::Failure(WrapError(NetworkErrors::RpcGameplayFailed, std::move(executed).ErrorValue()));
                return executed;
            } catch (...) {  // NOSONAR: Required module exception containment boundary.
                // A non-standard throw is also a terminal Gameplay failure; never retry an accepted logical command.
                return Result<void>::Failure(MakeError(NetworkErrors::RpcGameplayFailed));
            }
        }
    }  // namespace

    /** @copydoc RpcGameplayDispatch::ValidateTarget */
    Result<void> RpcGameplayDispatch::ValidateTarget(const Peer &peer, const RpcDescriptor &descriptor, const ReplicationRoleBinding &role,
                                                     const NetworkPeerId wireRecipient) const {
        if (peer.role == RpcRemoteRole::Client) {
            if (descriptor.direction != RpcDirection::ClientToAuthority || descriptor.target != RpcTarget::Authority ||
                role.role != ReplicationExecutionRole::AuthorityServer || wireRecipient.IsValid())
                return Result<void>::Failure(MakeError(NetworkErrors::ReplicationAuthorityDenied));
        } else {
            using enum RpcTarget;
            if (descriptor.direction != RpcDirection::AuthorityToClient || role.role == ReplicationExecutionRole::AuthorityServer ||
                !wireRecipient.IsValid() || wireRecipient != peer.localRecipient || role.localPeer != peer.localRecipient)
                return Result<void>::Failure(MakeError(NetworkErrors::ReplicationAuthorityDenied));
            switch (descriptor.target) {
                case InvokingClient:
                case AllClients:
                    break;
                case ObjectOwner:
                    if (!role.autonomousOwner || *role.autonomousOwner != peer.localRecipient)
                        return Result<void>::Failure(MakeError(NetworkErrors::ReplicationAuthorityDenied));
                    break;
                case Authority:
                case Count:
                    return Result<void>::Failure(MakeError(NetworkErrors::ReplicationAuthorityDenied));
            }
        }
        using enum RpcCallerPermission;
        switch (descriptor.permission) {
            case AuthenticatedPeer:
                return Result<void>::Success();
            case ObjectOwner:
                if (role.autonomousOwner && *role.autonomousOwner == peer.identity)
                    return Result<void>::Success();
                break;
            case AuthorityOnly:
                if (peer.role == RpcRemoteRole::Authority)
                    return Result<void>::Success();
                break;
            case Custom:
                return Result<void>::Success();  // The pinned binding's exact host policy is required before queue or execution.
            case Count:
                break;
        }
        return Result<void>::Failure(MakeError(NetworkErrors::ReplicationAuthorityDenied));
    }

    /** @copydoc RpcGameplayDispatch::ObservePublication */
    bool RpcGameplayDispatch::ObservePublication(const ReplicationRoleBinding &binding) noexcept {
        const auto last = std::ranges::lower_bound(handoffs_, binding.object, {}, &ReplicationRoleBinding::object);
        if (last == handoffs_.end() || last->object != binding.object)
            return true;
        if (last->revision >= binding.revision)
            return *last == binding;
        if (last->session != binding.session || last->schema != binding.schema || last->schemaVersion != binding.schemaVersion ||
            last->role != binding.role)
            return false;
        *last = binding;
        return true;
    }

    /** @copydoc RpcGameplayDispatch::HasHandoffCapacity */
    bool RpcGameplayDispatch::HasHandoffCapacity(const ReplicationWorldReadLease &world, NetworkObjectId object) noexcept {
        if (handoffs_.size() < limits_.maximumObjects || std::ranges::binary_search(handoffs_, object, {}, &ReplicationRoleBinding::object))
            return true;
        const auto entries = world.Mapping().Entries();
        std::erase_if(handoffs_, [&](const ReplicationRoleBinding &last) {
            return last.session != world.Descriptor().session ||
                   !std::ranges::binary_search(entries, last.object, {}, &NetworkObjectMappingEntry::object);
        });
        return handoffs_.size() < limits_.maximumObjects;
    }

    /** @copydoc RpcGameplayDispatch::ValidateLive */
    Result<ReplicationWorldReadLease> RpcGameplayDispatch::ValidateLive(const Peer &peer, const Object &object,
                                                                        const RpcDescriptor &descriptor, const NetworkPeerId wireRecipient,
                                                                        const std::uint64_t nowTick, const Runtime::RuntimePhase phase,
                                                                        Runtime::EntityRef &entity) {
        const auto &target = object.identity;
        if (const auto admitted = peer.session->AdmitGameplay(peer.connection, peer.generation, nowTick); admitted.HasError())
            return Result<ReplicationWorldReadLease>::Failure(admitted.ErrorValue());
        const auto active = world_.ActiveDescriptor();
        if (active.HasError())
            return Result<ReplicationWorldReadLease>::Failure(active.ErrorValue());
        auto lease = world_.Acquire({active.Value().scene, active.Value().session, phase, nowTick, {}});
        if (lease.HasError())
            return Result<ReplicationWorldReadLease>::Failure(lease.ErrorValue());
        const auto role = object.role->Snapshot();
        if (role.HasError())
            return Result<ReplicationWorldReadLease>::Failure(role.ErrorValue());
        const auto mapped = ResolveRole(lease.Value(), role.Value(), target);
        if (mapped.HasError())
            return Result<ReplicationWorldReadLease>::Failure(mapped.ErrorValue());
        if (!ObservePublication(role.Value()))
            return Result<ReplicationWorldReadLease>::Failure(MakeError(NetworkErrors::ReplicationRoleTransitionStale));
        if (const auto allowed = ValidateTarget(peer, descriptor, role.Value(), wireRecipient); allowed.HasError())
            return Result<ReplicationWorldReadLease>::Failure(allowed.ErrorValue());
        entity = mapped.Value();
        return Result<ReplicationWorldReadLease>::Success(std::move(lease).Value());
    }

    /** @copydoc RpcGameplayDispatch::ValidateOwnershipPeer */
    Result<void> RpcGameplayDispatch::ValidateOwnershipPeer(const std::optional<ReplicationOwnershipPeer> &peer,
                                                            const std::uint64_t nowTick) const {
        if (!peer)
            return Result<void>::Success();
        const auto registered = std::ranges::find(peers_, peer->identity, &Peer::identity);
        if (registered == peers_.end() || registered->role != RpcRemoteRole::Client || registered->connection != peer->connection ||
            registered->generation != peer->generation)
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkLifecycleOperationStale));
        return registered->session->AdmitGameplay(peer->connection, peer->generation, nowTick);
    }

    /** @copydoc RpcGameplayDispatch::AcquireHandoffWorld */
    Result<ReplicationWorldReadLease> RpcGameplayDispatch::AcquireHandoffWorld(const ReplicationWorldWorkRequest &request,
                                                                               const ReplicationOwnershipTransfer &transfer,
                                                                               const std::uint64_t nowTick) {
        using Outcome = Result<ReplicationWorldReadLease>;
        const auto &expected = transfer.expected;
        // PrepareOwnershipTransfer has matched the expected binding to the live role.
        if (!ObservePublication(expected))
            return Outcome::Failure(MakeError(NetworkErrors::ReplicationRoleTransitionStale));
        if (auto admitted = ValidateOwnershipPeer(transfer.previous, nowTick); admitted.HasError())
            return Outcome::Failure(std::move(admitted).ErrorValue());
        if (auto admitted = ValidateOwnershipPeer(transfer.successor, nowTick); admitted.HasError())
            return Outcome::Failure(std::move(admitted).ErrorValue());
        auto live = world_.AcquireFor(request, ReplicationWorldCapability::PublishAuthority);
        if (live.HasError())
            return live;
        if (auto mapped = ResolveRole(live.Value(), expected, expected.object); mapped.HasError())
            return Outcome::Failure(std::move(mapped).ErrorValue());

        if (!HasHandoffCapacity(live.Value(), expected.object))
            return Outcome::Failure(MakeError(NetworkErrors::RpcCapacityExceeded));
        return live;
    }

    /** @copydoc RpcGameplayDispatch::TransferOwnershipAtSafePoint */
    Result<ReplicationRoleBinding> RpcGameplayDispatch::TransferOwnershipAtSafePoint(const ReplicationWorldWorkRequest &request,
                                                                                     const ReplicationOwnershipTransfer &transfer,
                                                                                     const std::uint64_t nowTick) {
        using Outcome = Result<ReplicationRoleBinding>;
        if (const auto owner = CheckOwner(); owner.HasError())
            return Outcome::Failure(owner.ErrorValue());
        if (draining_ || request.phase != Runtime::RuntimePhase::FixedUpdate)
            return Outcome::Failure(MakeError(NetworkErrors::ReplicationWorldPhaseInvalid));
        const auto &expected = transfer.expected;
        const auto object = std::ranges::find(objects_, expected.object, &Object::identity);
        if (object == objects_.end())
            return Outcome::Failure(MakeError(NetworkErrors::NetworkObjectMappingUnknown));
        auto candidate = PrepareOwnershipTransfer(transfer, *object->role);
        if (candidate.HasError())
            return candidate;
        auto live = AcquireHandoffWorld(request, transfer, nowTick);
        if (live.HasError())
            return Outcome::Failure(std::move(live).ErrorValue());
        const auto &next = candidate.Value();
        // This is the last cancellation point. No user code or owner-thread work can interleave the two calls.
        if (request.cancellation.IsCancellationRequested())
            return Outcome::Failure(MakeError(NetworkErrors::ReplicationWorldCancelled));
        if (auto staged = object->role->Stage({expected.revision, next}); staged.HasError())
            return Outcome::Failure(std::move(staged).ErrorValue());
        if (auto committed = object->role->CommitAtSafePoint(next.revision); committed.HasError())
            return Outcome::Failure(std::move(committed).ErrorValue());
        // Creation reserves the full bound. All mutations below are allocation-free and cannot call user code.
        static_assert(std::is_nothrow_copy_constructible_v<ReplicationRoleBinding> &&
                      std::is_nothrow_move_assignable_v<ReplicationRoleBinding>);
        const auto slot = std::ranges::lower_bound(handoffs_, next.object, {}, &ReplicationRoleBinding::object);
        if (slot != handoffs_.end() && slot->object == next.object)
            *slot = next;
        else
            handoffs_.insert(slot, next);
        return candidate;
    }

    /** @copydoc RpcGameplayDispatch::DrainAtGameplaySafePoint */
    Result<RpcDispatchReport> RpcGameplayDispatch::DrainAtGameplaySafePoint(const ReplicationWorldWorkRequest &request) {
        if (const auto owner = CheckOwner(); owner.HasError())
            return Result<RpcDispatchReport>::Failure(owner.ErrorValue());
        if (request.phase != Runtime::RuntimePhase::FixedUpdate || request.simulationTick == 0)
            return Result<RpcDispatchReport>::Failure(MakeError(NetworkErrors::ReplicationWorldPhaseInvalid));
        if (request.cancellation.IsCancellationRequested())
            return Result<RpcDispatchReport>::Failure(MakeError(NetworkErrors::ReplicationWorldCancelled));
        const auto active = world_.ActiveDescriptor();
        if (active.HasError()) {
            if (!pending_.empty())
                CancelPending();
            return Result<RpcDispatchReport>::Failure(active.ErrorValue());
        }
        if (request.scene != active.Value().scene || request.session != active.Value().session)
            return Result<RpcDispatchReport>::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        if (draining_)
            return Result<RpcDispatchReport>::Failure(MakeError(NetworkErrors::GameplayDispatchRejected));
        [[maybe_unused]] const auto self = shared_from_this();
        const DispatchFlagGuard guard{draining_};
        RpcDispatchReport report;
        const auto count = std::min(pending_.size(), limits_.maximumPerDrain);
        for (std::size_t index = 0; index < count; ++index) {
            if (stopped_ || pending_.empty() || request.cancellation.IsCancellationRequested())
                break;
            Pending command = std::move(pending_.front());
            pending_.erase(pending_.begin());
            DispatchPending(command, request, report);
        }
        ObserveTotals();
        return Result<RpcDispatchReport>::Success(std::move(report));
    }

    /** @copydoc RpcGameplayDispatch::DispatchPending */
    void RpcGameplayDispatch::DispatchPending(const Pending &command, const ReplicationWorldWorkRequest &request,
                                              RpcDispatchReport &report) {
        ++report.consumed;
        auto fallback = NetworkRpcOutcome::Rejected;
        if (const auto executed = ExecutePending(command, request, fallback); executed.HasError()) {
            const bool cancelled = command.cancellation.IsCancellationRequested() || request.cancellation.IsCancellationRequested();
            ObserveTerminal(command, cancelled ? NetworkRpcOutcome::Cancelled : Classify(executed.ErrorValue(), fallback),
                            request.simulationTick);
            if (cancelled)
                ++terminals_.cancelled;
            else
                ++terminals_.failed;
            ++report.rejected;
            report.lastError = executed.ErrorValue();
        } else {
            ObserveTerminal(command, NetworkRpcOutcome::Executed, request.simulationTick);
            ++terminals_.succeeded;
            ++report.invoked;
        }
    }

    /** @copydoc RpcGameplayDispatch::ExecuteBinding */
    Result<void> RpcGameplayDispatch::ExecuteBinding(const Pending &command, const ReplicationWorldWorkRequest &request,
                                                     const Binding &binding, const Peer &peer, const Object &object,
                                                     NetworkRpcOutcome &fallback) {
        const Binding pinned = binding.Pin();
        const Peer pinnedPeer = peer;
        const Object pinnedObject = object;
        Runtime::EntityRef entity;
        const auto live = ValidateLive(pinnedPeer, pinnedObject, *pinned.descriptor, command.recipient, request.simulationTick,
                                       Runtime::RuntimePhase::FixedUpdate, entity);
        const auto handler = pinned.handler.lock();
        if (live.HasError())
            return Result<void>::Failure(live.ErrorValue());
        if (!handler) {
            fallback = NetworkRpcOutcome::Target;
            return Result<void>::Failure(MakeError(NetworkErrors::GameplayDispatchRejected));
        }
        if (live.Value().IsRevoked() || live.Value().Cancellation().IsCancellationRequested())
            return Result<void>::Failure(MakeError(NetworkErrors::GameplayDispatchRejected));
        const auto revision = revocationRevision_;
        const auto matchesCommand = [&] {
            return entity == command.entity && pinnedObject.role->IsCurrent(command.role);
        };
        if (!matchesCommand())
            return Result<void>::Failure(MakeError(NetworkErrors::RpcPermissionDenied));
        if (const auto allowed = AuthorizePolicy(pinned, pinnedPeer, pinnedObject, command.values); allowed.HasError())
            return allowed;
        if (stopped_ || revision != revocationRevision_ || command.cancellation.IsCancellationRequested() ||
            request.cancellation.IsCancellationRequested() || live.Value().IsRevoked())
            return Result<void>::Failure(MakeError(NetworkErrors::GameplayDispatchRejected));
        if (const auto revalidated = ValidateLive(pinnedPeer, pinnedObject, *pinned.descriptor, command.recipient, request.simulationTick,
                                                  Runtime::RuntimePhase::FixedUpdate, entity);
            revalidated.HasError())
            return Result<void>::Failure(revalidated.ErrorValue());
        if (!matchesCommand())
            return Result<void>::Failure(MakeError(NetworkErrors::RpcPermissionDenied));
        const RpcGameplayContext context{pinnedPeer.identity, command.object,        entity, request.scene, request.session,
                                         command.sequence,    request.simulationTick};
        return InvokeGameplay(*handler, context, command.values);
    }

    /** @copydoc RpcGameplayDispatch::ExecutePending */
    Result<void> RpcGameplayDispatch::ExecutePending(const Pending &command, const ReplicationWorldWorkRequest &request,
                                                     NetworkRpcOutcome &fallback) {
        if (command.scene != request.scene || command.session != request.session)
            return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        if (command.cancellation.IsCancellationRequested())
            return Result<void>::Failure(MakeError(NetworkErrors::SessionCancelled));
        const auto peer = std::ranges::find_if(peers_, [&command](const Peer &entry) {
            return entry.connection == command.connection && entry.generation == command.generation;
        });
        const auto object = std::ranges::find_if(objects_, [&command](const Object &entry) {
            return entry.identity == command.object;
        });
        const auto binding = std::ranges::find_if(bindings_, [&command](const Binding &entry) {
            return entry.id == command.id;
        });
        if (peer == peers_.end() || object == objects_.end() || binding == bindings_.end())
            return Result<void>::Failure(MakeError(NetworkErrors::GameplayDispatchRejected));
        try {
            return ExecuteBinding(command, request, *binding, *peer, *object, fallback);
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(NetworkErrors::RpcCapacityExceeded));
        } catch (const std::invalid_argument &) {
            return Result<void>::Failure(MakeError(NetworkErrors::GameplayDispatchRejected));
        } catch (const std::out_of_range &) {
            return Result<void>::Failure(MakeError(NetworkErrors::GameplayDispatchRejected));
        } catch (...) {
            // Module callbacks may throw non-standard values; no exception may cross the host Gameplay boundary.
            return Result<void>::Failure(MakeError(NetworkErrors::GameplayDispatchRejected));
        }
    }

}  // namespace Horo::Network
