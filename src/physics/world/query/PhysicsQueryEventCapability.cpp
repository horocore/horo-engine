#include "../../PhysicsWorldInternal.h"

#include <algorithm>
#include <limits>

namespace Horo::Physics {
    namespace {
        /** @brief Validates exact client evidence before any borrowed world access. */
        [[nodiscard]] Result<PhysicsWorld *> ResolveAccess(const PhysicsQueryEventCapabilityState &state,
                                                           const PhysicsQueryEventIdentity requested) {
            if (state.ownerThread != std::this_thread::get_id())
                return Result<PhysicsWorld *>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
            if (!requested.world.IsValid() || requested.world != state.identity.world)
                return Result<PhysicsWorld *>::Failure(MakeError(PhysicsErrors::HandleWorldMismatch));
            if (requested.capabilityGeneration == 0 || requested.capabilityGeneration != state.identity.capabilityGeneration)
                return Result<PhysicsWorld *>::Failure(MakeError(PhysicsErrors::CapabilityStale));
            if (state.revoked || state.revocation.IsCancellationRequested())
                return Result<PhysicsWorld *>::Failure(MakeError(PhysicsErrors::CapabilityRevoked));
            if (state.stale || state.world == nullptr)
                return Result<PhysicsWorld *>::Failure(MakeError(PhysicsErrors::CapabilityStale));
            return Result<PhysicsWorld *>::Success(state.world);
        }

        struct QueryBatchAdmission final {
            PhysicsPublishedTick published;
            std::uint32_t admittedThisTick{};
        };

        /** @brief Prune dead admissions on the world owner thread before reserving another bounded slot. */
        bool RetiredAdmission(const std::weak_ptr<PhysicsQueryEventCapabilityState> &weak) {
            const auto access = weak.lock();
            if (!access || access->revoked)
                return true;
            if (!access->revocation.IsCancellationRequested())
                return false;
            // A retained client can outlive both its module and this registry entry.
            access->revoked = true;
            access->world = nullptr;
            return true;
        }

        /** @brief Validate a pending batch's borrowed admission before dereferencing world-owned query storage. */
        Result<void> ValidatePendingAccess(const PhysicsQueryBatchState &batch, const PhysicsWorld &world) {
            const auto &access = batch.Access();
            if (!access || access->stale || access->world != &world)
                return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityStale));
            if (access->revoked || access->revocation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityRevoked));
            return Result<void>::Success();
        }

        template <typename WorldImpl>
        [[nodiscard]] Result<QueryBatchAdmission> ValidateBatchAdmission(const PhysicsWorld &world, WorldImpl &impl,
                                                                         const std::size_t commandCount) {
            if (impl.state != PhysicsWorldState::ActiveSolver || impl.runtime->state != PhysicsRuntimeState::Ready)
                return Result<QueryBatchAdmission>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
            if (impl.stepping)
                return Result<QueryBatchAdmission>::Failure(MakeError(PhysicsErrors::InvalidState));
            const auto &budgets = impl.settings.Values().budgets;
            if (commandCount == 0 || commandCount > budgets.maximumQueriesPerTick || commandCount > budgets.maximumQueries)
                return Result<QueryBatchAdmission>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
            if (impl.queryBatch.pending) {
                if (!impl.queryBatch.pending->IsTerminal())
                    return Result<QueryBatchAdmission>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
                impl.queryBatch.pending.reset();
            }
            const auto published = world.PublishedTick();
            if (published.completedTick == 0)
                return Result<QueryBatchAdmission>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
            const auto admittedThisTick = impl.queryBatch.tick == published.completedTick ? impl.queryBatch.admissions : 0;
            if (commandCount > budgets.maximumQueriesPerTick - admittedThisTick)
                return Result<QueryBatchAdmission>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
            return Result<QueryBatchAdmission>::Success({published, admittedThisTick});
        }

        template <typename WorldImpl>
        [[nodiscard]] Result<void> ValidateBatchCommands(const PhysicsQueryEventCapabilityState &state, WorldImpl &impl,
                                                         const std::span<const PhysicsQueryCommand> commands,
                                                         const PhysicsPublishedTick &published) {
            std::uint64_t hitCapacity{};
            for (const auto &command : commands) {
                if (command.identity.world != state.identity.world)
                    return Result<void>::Failure(MakeError(PhysicsErrors::HandleWorldMismatch));
                if (command.identity.capabilityGeneration != state.identity.capabilityGeneration)
                    return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityStale));
                if (command.expectedPublicationRevision != published.publicationRevision)
                    return Result<void>::Failure(MakeError(PhysicsErrors::QuerySnapshotStale));
                if (const auto valid = ValidatePhysicsQueryDescriptor(command.descriptor, impl.identity, impl.querySceneGeneration);
                    valid.HasError())
                    return Result<void>::Failure(valid.ErrorValue());
                hitCapacity += command.descriptor.maximumHitCount;
                if (hitCapacity > MaximumPhysicsQueryBatchHits)
                    return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
            }
            return Result<void>::Success();
        }

        template <typename WorldImpl>
        [[nodiscard]] Result<std::shared_ptr<PhysicsQueryBatchState>> QueueQueryBatch(
            const PhysicsWorld &world, WorldImpl &impl, const std::shared_ptr<PhysicsQueryEventCapabilityState> &access,
            const std::span<const PhysicsQueryCommand> commands) {
            const auto admission = ValidateBatchAdmission(world, impl, commands.size());
            if (admission.HasError())
                return Result<std::shared_ptr<PhysicsQueryBatchState>>::Failure(admission.ErrorValue());
            if (const auto validation = ValidateBatchCommands(*access, impl, commands, admission.Value().published); validation.HasError())
                return Result<std::shared_ptr<PhysicsQueryBatchState>>::Failure(validation.ErrorValue());
            try {
                auto batch = access->allocateBatch(commands, access);
                impl.queryBatch.pending = batch;
                impl.queryBatch.tick = admission.Value().published.completedTick;
                impl.queryBatch.admissions = admission.Value().admittedThisTick + static_cast<std::uint32_t>(commands.size());
                return Result<std::shared_ptr<PhysicsQueryBatchState>>::Success(std::move(batch));
            } catch (const std::bad_alloc &) {
                return Result<std::shared_ptr<PhysicsQueryBatchState>>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
            }
        }

        [[nodiscard]] bool PrepareBatchEntries(const PhysicsWorld &world, const std::shared_ptr<PhysicsQueryBatchState> &batch,
                                               const PhysicsPublishedTick &published, PhysicsQueryBatchCompletion &completed) {
            for (const auto &command : batch->Commands()) {
                if (batch->IsTerminal())
                    return false;
                PhysicsQueryBatchEntry entry;
                entry.hits.resize(command.descriptor.maximumHitCount);
                const auto result = world.Query(command.descriptor, entry.hits);
                if (result.HasError()) {
                    (void)batch->Fail(result.ErrorValue());
                    return false;
                }
                entry.hits.resize(result.Value().hitCount);
                entry.completion = {result.Value(), published.completedTick, published.publicationRevision};
                completed.entries.push_back(std::move(entry));
            }
            return true;
        }
    }  // namespace

    /** @copydoc PhysicsQueryEventCapability::Identity */
    PhysicsQueryEventIdentity PhysicsQueryEventCapability::Identity() const noexcept {
        return state_ ? state_->identity : PhysicsQueryEventIdentity{};
    }

    Result<void> PhysicsQueryEventCapability::ValidateQueryPublication(const std::uint64_t sceneGeneration,
                                                                       const std::uint64_t completedTick,
                                                                       const std::uint64_t publicationRevision) const {
        if (!state_)
            return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityStale));
        const auto access = ResolveAccess(*state_, state_->identity);
        if (access.HasError())
            return Result<void>::Failure(access.ErrorValue());
        const auto &world = *access.Value();
        const auto &impl = *world.impl_;
        if (impl.state != PhysicsWorldState::ActiveSolver || impl.runtime->state != PhysicsRuntimeState::Ready)
            return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (impl.stepping)
            return Result<void>::Failure(MakeError(PhysicsErrors::InvalidState));
        const auto published = world.PublishedTick();
        if (published.completedTick == 0 || published.completedTick != completedTick ||
            published.publicationRevision != publicationRevision || impl.querySceneGeneration != sceneGeneration)
            return Result<void>::Failure(MakeError(PhysicsErrors::QuerySnapshotStale));
        return Result<void>::Success();
    }

    /** @copydoc PhysicsQueryBatchHandle::Cancel */
    bool PhysicsQueryBatchHandle::Cancel() const noexcept {
        return state_ && state_->Cancel();
    }

    /** @copydoc PhysicsQueryBatchHandle::Poll */
    Result<std::shared_ptr<const PhysicsQueryBatchCompletion>> PhysicsQueryBatchHandle::Poll() const {
        if (!state_)
            return Result<std::shared_ptr<const PhysicsQueryBatchCompletion>>::Failure(MakeError(PhysicsErrors::CapabilityStale));
        return state_->Poll();
    }

    /** @copydoc PhysicsWorld::IssueQueryEventCapability */
    Result<PhysicsQueryEventCapability> PhysicsWorld::IssueQueryEventCapability() {
        return IssueQueryEventCapability(CancellationToken{});
    }

    /** @copydoc PhysicsWorld::IssueQueryEventCapability */
    Result<PhysicsQueryEventCapability> PhysicsWorld::IssueQueryEventCapability(const CancellationToken &revocation) {
        if (revocation.IsCancellationRequested())
            return Result<PhysicsQueryEventCapability>::Failure(MakeError(PhysicsErrors::CapabilityRevoked));
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Result<PhysicsQueryEventCapability>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->state == PhysicsWorldState::ActiveNull || impl_->runtime->state != PhysicsRuntimeState::Ready)
            return Result<PhysicsQueryEventCapability>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (impl_->state != PhysicsWorldState::ActiveSolver || impl_->stepping)
            return Result<PhysicsQueryEventCapability>::Failure(MakeError(PhysicsErrors::InvalidState));
        if (impl_->queryEvents.nextCapabilityGeneration == 0)
            return Result<PhysicsQueryEventCapability>::Failure(MakeError(PhysicsErrors::GenerationExhausted));
        std::erase_if(impl_->queryEvents.capabilities, RetiredAdmission);
        if (impl_->queryEvents.capabilities.size() >= MaximumPhysicsQueryEventCapabilitiesPerWorld)
            return Result<PhysicsQueryEventCapability>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        try {
            auto state = std::make_shared<PhysicsQueryEventCapabilityState>(
                +[](const std::span<const PhysicsQueryCommand> commands, std::shared_ptr<PhysicsQueryEventCapabilityState> access) {
                return std::make_shared<PhysicsQueryBatchState>(commands, std::move(access));
            });
            state->world = this;
            state->identity = {impl_->identity, impl_->queryEvents.nextCapabilityGeneration};
            state->ownerThread = impl_->runtime->ownerThread;
            state->revocation = revocation;
            impl_->queryEvents.capabilities.push_back(state);
            impl_->queryEvents.nextCapabilityGeneration =
                impl_->queryEvents.nextCapabilityGeneration == std::numeric_limits<std::uint64_t>::max()
                    ? 0
                    : impl_->queryEvents.nextCapabilityGeneration + 1;
            return Result<PhysicsQueryEventCapability>::Success(PhysicsQueryEventCapability{std::move(state)});
        } catch (const std::bad_alloc &) {
            return Result<PhysicsQueryEventCapability>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        }
    }

    /** @copydoc PhysicsWorld::RevokeQueryEventCapability */
    Result<void> PhysicsWorld::RevokeQueryEventCapability(const PhysicsQueryEventCapability &capability) const {
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Result<void>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (!capability.state_)
            return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityStale));
        auto &state = *capability.state_;
        if (state.identity.world != impl_->identity)
            return Result<void>::Failure(MakeError(PhysicsErrors::HandleWorldMismatch));
        if (state.stale || state.world != this)
            return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityStale));
        state.revoked = true;
        state.world = nullptr;
        if (impl_->queryBatch.pending && impl_->queryBatch.pending->Access() == capability.state_)
            (void)impl_->queryBatch.pending->FailCode(PhysicsErrors::CapabilityRevoked);
        return Result<void>::Success();
    }

    /** @copydoc PhysicsQueryEventCapability::SubmitBatch */
    Result<PhysicsQueryBatchHandle> PhysicsQueryEventCapability::SubmitBatch(const std::span<const PhysicsQueryCommand> commands) const {
        if (!state_)
            return Result<PhysicsQueryBatchHandle>::Failure(MakeError(PhysicsErrors::CapabilityStale));
        const auto access = ResolveAccess(*state_, commands.empty() ? state_->identity : commands.front().identity);
        if (access.HasError())
            return Result<PhysicsQueryBatchHandle>::Failure(access.ErrorValue());
        PhysicsWorld &world = *access.Value();
        auto batch = QueueQueryBatch(world, *world.impl_, state_, commands);
        if (batch.HasError())
            return Result<PhysicsQueryBatchHandle>::Failure(batch.ErrorValue());
        return Result<PhysicsQueryBatchHandle>::Success(PhysicsQueryBatchHandle{std::move(batch).Value()});
    }

    /** @copydoc PhysicsWorld::ProcessQueryBatch */
    Result<void> PhysicsWorld::ProcessQueryBatch() {
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Result<void>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->stepping)
            return Result<void>::Failure(MakeError(PhysicsErrors::InvalidState));
        auto batch = std::move(impl_->queryBatch.pending);
        if (!batch)
            return Result<void>::Success();
        if (batch->IsTerminal())
            return Result<void>::Success();
        if (impl_->state != PhysicsWorldState::ActiveSolver || impl_->runtime->state != PhysicsRuntimeState::Ready) {
            (void)batch->FailCode(PhysicsErrors::CapabilityUnavailable);
            return Result<void>::Success();
        }
        if (const auto valid = ValidatePendingAccess(*batch, *this); valid.HasError()) {
            (void)batch->Fail(valid.ErrorValue());
            return Result<void>::Success();
        }
        const auto published = PublishedTick();
        if (published.completedTick == 0 || batch->Commands().front().expectedPublicationRevision != published.publicationRevision) {
            (void)batch->FailCode(PhysicsErrors::QuerySnapshotStale);
            return Result<void>::Success();
        }
        try {
            auto completed = std::make_shared<PhysicsQueryBatchCompletion>();
            completed->entries.reserve(batch->Commands().size());
            if (!PrepareBatchEntries(*this, batch, published, *completed))
                return Result<void>::Success();
            (void)batch->Complete(std::move(completed));
        } catch (const std::bad_alloc &) {
            (void)batch->FailCode(PhysicsErrors::CapacityExceeded);
        }
        return Result<void>::Success();
    }

    /** @copydoc PhysicsQueryEventCapability::Submit */
    Result<PhysicsQueryCompletion> PhysicsQueryEventCapability::Submit(const PhysicsQueryCommand &command,
                                                                       const std::span<PhysicsQueryHit> hits) const {
        if (!state_)
            return Result<PhysicsQueryCompletion>::Failure(MakeError(PhysicsErrors::CapabilityStale));
        const auto access = ResolveAccess(*state_, command.identity);
        if (access.HasError())
            return Result<PhysicsQueryCompletion>::Failure(access.ErrorValue());
        const PhysicsWorld &world = *access.Value();
        const auto &impl = *world.impl_;
        if (impl.state != PhysicsWorldState::ActiveSolver || impl.runtime->state != PhysicsRuntimeState::Ready)
            return Result<PhysicsQueryCompletion>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (impl.stepping)
            return Result<PhysicsQueryCompletion>::Failure(MakeError(PhysicsErrors::InvalidState));
        if (command.descriptor.world != command.identity.world)
            return Result<PhysicsQueryCompletion>::Failure(MakeError(PhysicsErrors::HandleWorldMismatch));
        const PhysicsPublishedTick published = world.PublishedTick();
        if (published.completedTick == 0)
            return Result<PhysicsQueryCompletion>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (command.expectedPublicationRevision != published.publicationRevision)
            return Result<PhysicsQueryCompletion>::Failure(MakeError(PhysicsErrors::QuerySnapshotStale));
        const auto result = world.Query(command.descriptor, hits);
        if (result.HasError())
            return Result<PhysicsQueryCompletion>::Failure(result.ErrorValue());
        return Result<PhysicsQueryCompletion>::Success({result.Value(), published.completedTick, published.publicationRevision});
    }

    /** @copydoc PhysicsQueryEventCapability::ReadEvents */
    Result<PhysicsEventReadCompletion> PhysicsQueryEventCapability::ReadEvents(const PhysicsEventReadCommand &command,
                                                                               const std::span<PhysicsEventRecord> records) const {
        return ReadEventPublication(command, records, {});
    }

    /** @copydoc PhysicsQueryEventCapability::ReadEventsForBody */
    Result<PhysicsEventReadCompletion> PhysicsQueryEventCapability::ReadEventsForBody(const PhysicsEventReadCommand &command,
                                                                                      const BodyHandle body,
                                                                                      const std::span<PhysicsEventRecord> records) const {
        return ReadEventsForBodies(command, std::span{&body, 1}, records);
    }

    /** @copydoc PhysicsQueryEventCapability::ReadEventsForBodies */
    Result<PhysicsEventReadCompletion> PhysicsQueryEventCapability::ReadEventsForBodies(const PhysicsEventReadCommand &command,
                                                                                        const std::span<const BodyHandle> bodies,
                                                                                        const std::span<PhysicsEventRecord> records) const {
        if (bodies.empty() || bodies.size() > MaximumEventBodyFilter)
            return Result<PhysicsEventReadCompletion>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        return ReadEventPublication(command, records, bodies);
    }

    namespace {
        /** @brief Checks the caller's budget and the exact event publication without touching output. */
        Result<void> ValidateEventRead(const PhysicsEventReadCommand &command, const std::size_t outputCapacity,
                                       const std::uint32_t eventBudget, const PhysicsPublishedTick &published,
                                       const std::uint64_t eventTick) {
            if (command.maximumRecords == 0 || command.maximumRecords > eventBudget || outputCapacity > eventBudget)
                return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
            if (published.completedTick == 0)
                return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
            if (command.completedTick != published.eventTick || command.publicationRevision != published.publicationRevision ||
                eventTick != published.eventTick)
                return Result<void>::Failure(MakeError(PhysicsErrors::QuerySnapshotStale));
            return Result<void>::Success();
        }

        /** @brief Rejects a foreign or malformed filter before any matching records can be written. */
        Result<void> ValidateEventBodies(const std::span<const BodyHandle> bodies, const PhysicsWorldId world) {
            for (const auto body : bodies)
                if (const auto owner = ValidatePhysicsHandleOwner(body, world); owner.HasError())
                    return owner;
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc PhysicsQueryEventCapability::ReadEventPublication */
    Result<PhysicsEventReadCompletion> PhysicsQueryEventCapability::ReadEventPublication(const PhysicsEventReadCommand &command,
                                                                                         const std::span<PhysicsEventRecord> records,
                                                                                         const std::span<const BodyHandle> bodies) const {
        if (!state_)
            return Result<PhysicsEventReadCompletion>::Failure(MakeError(PhysicsErrors::CapabilityStale));
        const auto access = ResolveAccess(*state_, command.identity);
        if (access.HasError())
            return Result<PhysicsEventReadCompletion>::Failure(access.ErrorValue());
        const PhysicsWorld &world = *access.Value();
        const auto &impl = *world.impl_;
        if (impl.state != PhysicsWorldState::ActiveSolver || impl.runtime->state != PhysicsRuntimeState::Ready)
            return Result<PhysicsEventReadCompletion>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (impl.stepping)
            return Result<PhysicsEventReadCompletion>::Failure(MakeError(PhysicsErrors::InvalidState));
        const auto &events = impl.queryEvents.events;
        if (const auto admitted = ValidateEventRead(command, records.size(), impl.settings.Values().budgets.maximumEvents,
                                                    world.PublishedTick(), events.PublishedTick());
            admitted.HasError())
            return Result<PhysicsEventReadCompletion>::Failure(admitted.ErrorValue());
        if (bodies.empty())
            return Result<PhysicsEventReadCompletion>::Success(events.CopyPublishedEvents(records, command.maximumRecords));
        if (const auto owner = ValidateEventBodies(bodies, command.identity.world); owner.HasError())
            return Result<PhysicsEventReadCompletion>::Failure(owner.ErrorValue());
        return Result<PhysicsEventReadCompletion>::Success(events.CopyPublishedBodyEvents(records, command.maximumRecords, bodies));
    }
}  // namespace Horo::Physics
