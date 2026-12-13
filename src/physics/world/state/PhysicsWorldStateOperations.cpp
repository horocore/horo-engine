#include "../snapshot/storage/PhysicsWorldSnapshotState.h"

namespace Horo::Physics {
    namespace {
        Result<std::shared_ptr<Detail::PhysicsWorldSnapshotState>> StateOwner(auto &owner) {
            using Outcome = Result<std::shared_ptr<Detail::PhysicsWorldSnapshotState>>;
            if (owner.runtime->ownerThread != std::this_thread::get_id())
                return Outcome::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
            if (!owner.snapshots)
                return Outcome::Failure(MakeError(owner.runtime->mode == PhysicsRuntimeMode::Null ? PhysicsErrors::OperationUnsupported
                                                                                                  : PhysicsErrors::CapabilityUnavailable));
            return Outcome::Success(owner.snapshots);
        }

        /** @brief Keeps replay within one retained topology and an explicit, consecutive command window. */
        Result<void> ValidateHistory(const PhysicsResimulationRequest &request, std::uint64_t tick, std::uint32_t commandLimit) {
            if (request.sceneGeneration == 0 || request.frames.empty())
                return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid));
            if (request.tickBudget > PhysicsResimulationRequest::MaximumTicks || request.frames.size() > request.tickBudget)
                return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
            for (const auto &frame : request.frames) {
                if (frame.tick == 0 || frame.tick != ++tick)
                    return Result<void>::Failure(MakeError(PhysicsErrors::CommandOrderInvalid));
                if (frame.commands.size() > commandLimit)
                    return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
                const PhysicsCommandOrderKey *previous{};
                for (const auto &command : frame.commands) {
                    const auto &order = command.order;
                    if (order.simulationTick != frame.tick || order.sceneGeneration != request.sceneGeneration ||
                        (previous && !PhysicsCommandOrderLess(*previous, order)))
                        return Result<void>::Failure(MakeError(PhysicsErrors::CommandOrderInvalid));
                    previous = &order;
                    const auto &change = command.bodyMutation;
                    if (!change || change->motion || change->shape || change->mass || change->motionSafety || change->continuousCollision ||
                        command.continuousCollision)
                        return Result<void>::Failure(MakeError(PhysicsErrors::OperationUnsupported,
                                                               "Retained-topology replay supports body velocity and wake commands only."));
                }
            }
            return Result<void>::Success();
        }

        /** @brief Uses the ordinary queue, solver and event projection with no live observers or external jobs. */
        Result<void> ReplayHistory(PhysicsWorld &candidate, const PhysicsResimulationRequest &request,
                                   const CancellationToken &cancellation) {
            for (const auto &frame : request.frames) {
                if (cancellation.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(PhysicsErrors::StateCancelled));
                for (const auto &command : frame.commands) {
                    const auto queued = candidate.QueueStructuralCommand(command);
                    if (queued.HasError())
                        return Result<void>::Failure(queued.ErrorValue());
                    if (queued.Value().status != PhysicsCommandAdmissionStatus::Deferred)
                        return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
                }
                if (const auto step = candidate.AdvanceFixedTick(
                        {.simulationTick = frame.tick, .sceneGeneration = request.sceneGeneration, .fixedDelta = request.fixedDelta});
                    step.HasError())
                    return step;
                if (candidate.PublishedTick().appliedCommands != frame.commands.size())
                    return Result<void>::Failure(MakeError(PhysicsErrors::CommandOrderInvalid));
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc PhysicsWorld::CaptureState */
    Result<PhysicsStateSnapshotLease> PhysicsWorld::CaptureState() const {
        if (!impl_)
            return Result<PhysicsStateSnapshotLease>::Failure(MakeError(PhysicsErrors::WorldInvalid));
        auto owner = StateOwner(*impl_);
        if (owner.HasError())
            return Result<PhysicsStateSnapshotLease>::Failure(owner.ErrorValue());
        return owner.Value()->Capture();
    }

    /** @copydoc PhysicsWorld::DecodeStateSnapshot */
    Result<PhysicsStateSnapshotLease> PhysicsWorld::DecodeStateSnapshot(std::span<const std::byte> bytes) const {
        if (!impl_)
            return Result<PhysicsStateSnapshotLease>::Failure(MakeError(PhysicsErrors::WorldInvalid));
        auto owner = StateOwner(*impl_);
        if (owner.HasError())
            return Result<PhysicsStateSnapshotLease>::Failure(owner.ErrorValue());
        return owner.Value()->Decode(bytes);
    }

    /** @copydoc PhysicsWorld::PrepareStateRestore */
    Result<PhysicsStateRestoreCandidate> PhysicsWorld::PrepareStateRestore(PhysicsStateSnapshotLease snapshot,
                                                                           const CancellationToken &cancellation) {
        if (!impl_)
            return Result<PhysicsStateRestoreCandidate>::Failure(MakeError(PhysicsErrors::WorldInvalid));
        auto owner = StateOwner(*impl_);
        if (owner.HasError())
            return Result<PhysicsStateRestoreCandidate>::Failure(owner.ErrorValue());
        return owner.Value()->PrepareRestore(std::move(snapshot), cancellation);
    }

    /** @copydoc PhysicsWorld::PrepareStateResimulation */
    Result<PhysicsStateRestoreCandidate> PhysicsWorld::PrepareStateResimulation(PhysicsStateSnapshotLease snapshot,
                                                                                const PhysicsResimulationRequest &request,
                                                                                const CancellationToken &cancellation) {
        using Outcome = Result<PhysicsStateRestoreCandidate>;
        if (!impl_)
            return Outcome::Failure(MakeError(PhysicsErrors::WorldInvalid));
        auto owner = StateOwner(*impl_);
        if (owner.HasError())
            return Outcome::Failure(owner.ErrorValue());
        if (cancellation.IsCancellationRequested())
            return Outcome::Failure(MakeError(PhysicsErrors::StateCancelled));
        if (!snapshot.IsValid())
            return Outcome::Failure(MakeError(PhysicsErrors::DescriptorInvalid));
        if (auto valid = ValidateHistory(request, snapshot->World().completedTick, impl_->settings.Values().budgets.maximumCommandsPerTick);
            valid.HasError())
            return Outcome::Failure(valid.ErrorValue());
        auto &state = *owner.Value();
        auto restore = state.PrepareRestore(std::move(snapshot), cancellation);
        if (restore.HasError())
            return restore;
        try {
            PhysicsWorld candidate{std::make_unique<Impl>(impl_->runtime, impl_->settings, impl_->simulation, state.pendingNative)};
            auto &view = *candidate.impl_;
            view.identity = impl_->identity;
            view.state = PhysicsWorldState::ActiveSolver;
            view.queryEvents.events.SwapState(*state.stagedEvents);
            const auto &start = state.pendingTick;
            view.publication.Commit(start.completedTick, start.appliedCommands, {start.eventCount, start.droppedEventCount, false});
            if (auto result = ReplayHistory(candidate, request, cancellation); result.HasError())
                return Outcome::Failure(result.ErrorValue());
            if (cancellation.IsCancellationRequested())
                return Outcome::Failure(MakeError(PhysicsErrors::StateCancelled));
            state.pendingTick = candidate.PublishedTick();
            view.queryEvents.events.SwapState(*state.stagedEvents);
            return restore;
        } catch (const std::bad_alloc &) {
            return Outcome::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        }
    }
}  // namespace Horo::Physics
