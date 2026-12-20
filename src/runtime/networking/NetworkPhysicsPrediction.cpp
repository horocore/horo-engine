#include "Horo/Network/NetworkPhysicsPrediction.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>
#include <array>
#include <new>
#include <utility>

namespace Horo::Network {
    namespace {
        using Command = Physics::PhysicsStructuralCommand;
        using Replay = Result<NetworkPhysicsReplayReport>;
        using Timeline = Result<std::unique_ptr<NetworkPhysicsPrediction>>;
        using Evidence = Result<NetworkPhysicsEvidence>;
        using PositionResult = Result<NetworkPredictionPosition>;
        using Snapshot = Result<Physics::PhysicsStateSnapshotLease>;

        /** @brief Project only committed mismatch evidence. Never expose a lease or replay a diagnostic decision into the world. */
        void ObservePublished(const NetworkPhysicsDiagnosticTarget *target, const NetworkPhysicsCorrection &correction,
                              const NetworkPhysicsEvidence &prediction) noexcept {
            if (!target || prediction.tick != correction.receipt.throughTick || prediction.hash == correction.hash)
                return;
            const NetworkPredictionComparison comparison{prediction.tick, target->field,   NetworkPredictionCategory::Physics,
                                                         prediction.hash, correction.hash, target->correctionMicrounits};
            static_cast<void>(target->collector.Observe(correction.scope.grant, target->previousSequence, correction.receipt, comparison));
        }

        /** @brief Claim and publish on the joined owner fence without intervening calls to the host. */
        Result<void> Publish(Result<Physics::PhysicsStateRestoreCandidate> staged) {
            if (staged.HasError())
                return Result<void>::Failure(staged.ErrorValue());
            auto candidate = std::move(staged).Value();
            const auto check = candidate.ValidatePublication();
            if (check.HasError())
                return check;
            candidate.Publish();
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc NetworkPhysicsPrediction::NetworkPhysicsPrediction */
    NetworkPhysicsPrediction::NetworkPhysicsPrediction(const NetworkPhysicsScope &scope,
                                                       const std::shared_ptr<const NetworkInputHistory> &inputs,
                                                       NetworkPhysicsLimits limits, NetworkPredictionPosition activation)
        : scope_(scope), inputs_(inputs), limits_(limits), activation_(std::move(activation)),
          slots_(std::make_unique<Slot[]>(limits.checkpoints)), latest_(scope.grant.firstTick - 1), corrected_(latest_) {
        if (limits.replay && limits.replay->commandsPerTick) {
            const auto count = limits.checkpoints * limits.replay->commandsPerTick;
            commands_ = std::make_unique<Command[]>(count);
            limits_.bytes -= count * sizeof(Command);
        }
    }

    /** @copydoc NetworkPhysicsPrediction::Create */
    Timeline NetworkPhysicsPrediction::Create(const NetworkPhysicsScope &scope, const std::shared_ptr<const NetworkInputHistory> &inputs,
                                              NetworkPhysicsLimits limits) {
        if (scope.closure != NetworkPredictionClosure::PhysicsOnly || !inputs || !scope.world.IsValid() || !scope.sceneGeneration ||
            scope.descriptor == Sha256Digest{})
            return Timeline::Failure(MakeError(NetworkErrors::ReplicationWorldInvalid));
        if (!limits.checkpoints || limits.checkpoints > MaximumNetworkInputWindow || !limits.bytes)
            return Timeline::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
        if (limits.replay) {
            const auto &policy = *limits.replay;
            if (policy.fixedDelta.ToNanoseconds() <= 0 || !policy.ticks || policy.ticks >= limits.checkpoints ||
                policy.ticks > Physics::PhysicsResimulationRequest::MaximumTicks ||
                policy.commandsPerTick > NetworkPhysicsReplayLimits::MaximumCommandsPerTick ||
                policy.totalCommands > policy.ticks * policy.commandsPerTick ||
                policy.commandsPerTick * limits.checkpoints * sizeof(Command) >= limits.bytes)
                return Timeline::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
        }
        const auto position = inputs->PredictionPosition(scope.grant);
        if (position.HasError())
            return Timeline::Failure(position.ErrorValue());
        if (position.Value().produced != scope.grant.firstTick - 1)
            return Timeline::Failure(MakeError(NetworkErrors::MessageDeliveryOutOfOrder));
        try {
            return Timeline::Success(
                std::unique_ptr<NetworkPhysicsPrediction>{new NetworkPhysicsPrediction(scope, inputs, limits, position.Value())});
        } catch (const std::bad_alloc &) {
            return Timeline::Failure(MakeError(NetworkErrors::ReplicationCapacityExceeded));
        }
    }

    /** @brief Require the exact owner-bound input publication at every safe point. */
    PositionResult NetworkPhysicsPrediction::Position(const NetworkPhysicsScope &current,
                                                      const NetworkInputAcknowledgement *receipt) const {
        if (std::this_thread::get_id() != owner_)
            return PositionResult::Failure(MakeError(NetworkErrors::ReplicationRoleWrongThread));
        const auto ledger = inputs_.lock();
        if (!slots_ || !ledger) {
            Retire();
            return PositionResult::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        }
        // Check the original activation first. A stale packet alone must never evict a valid owner's history.
        auto position = ledger->PredictionPosition(scope_.grant);
        if (position.HasError() || !activation_.SameActivation(position.Value())) {
            Retire();
            return PositionResult::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        }
        if (current != scope_)
            return PositionResult::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        if (receipt)
            return ledger->PredictionPosition(scope_.grant, receipt);
        return position;
    }

    /** @copydoc NetworkPhysicsPrediction::RefreshAuthority */
    Result<void> NetworkPhysicsPrediction::RefreshAuthority() {
        const auto current = Position(scope_);
        if (current.HasError())
            return Result<void>::Failure(current.ErrorValue());
        return Result<void>::Success();
    }

    /** @brief Fixed disjoint command storage, indexed by the same occurrence as the snapshot. */
    std::span<Command> NetworkPhysicsPrediction::Commands(Input::SimulationTick tick) const noexcept {
        if (!commands_)
            return {};
        const auto count = limits_.replay->commandsPerTick;
        return {commands_.get() + (tick % limits_.checkpoints) * count, count};
    }

    /** @copydoc NetworkPhysicsPrediction::Capture */
    Evidence NetworkPhysicsPrediction::Capture(const NetworkPhysicsScope &current, const Physics::PhysicsWorld &world,
                                               std::span<const Command> commands) {
        const auto position = Position(current);
        if (position.HasError())
            return Evidence::Failure(position.ErrorValue());
        if (world.Identity() != current.world)
            return Evidence::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        const auto publication = world.PublishedTick();
        const auto tick = publication.completedTick;
        if (tick <= latest_ || tick - latest_ != 1 || position.Value().produced != tick || position.Value().retired >= tick)
            return Evidence::Failure(MakeError(NetworkErrors::MessageDeliveryOutOfOrder));
        const auto destination = Commands(tick);
        if (commands.size() > destination.size())
            return Evidence::Failure(MakeError(NetworkErrors::ReplicationCapacityExceeded));
        if (limits_.replay && publication.appliedCommands != commands.size())
            return Evidence::Failure(MakeError(NetworkErrors::MessageDeliveryOutOfOrder));
        const Physics::PhysicsCommandOrderKey *previous{};
        for (const auto &command : commands) {
            const auto &key = command.order;
            if (key.simulationTick != tick || key.sceneGeneration != current.sceneGeneration ||
                key.worldGeneration != current.world.Value() || (previous && !Physics::PhysicsCommandOrderLess(*previous, key)))
                return Evidence::Failure(MakeError(NetworkErrors::MessageDeliveryOutOfOrder));
            previous = &key;
        }
        auto captured = world.CaptureState();
        if (captured.HasError())
            return Evidence::Failure(captured.ErrorValue());
        const auto &snapshot = captured.Value();
        if (snapshot->World().completedTick != tick)
            return Evidence::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        auto &slot = slots_[tick % limits_.checkpoints];
        const auto retained = bytes_ - slot.evidence.bytes;
        const auto charge = snapshot->RetainedPayloadBytes();
        if (charge > limits_.bytes - retained)
            return Evidence::Failure(MakeError(NetworkErrors::ReplicationCapacityExceeded));
        const NetworkPhysicsEvidence evidence{tick, ComputeSha256(snapshot->Bytes()), charge};
        std::ranges::copy(commands, destination.begin());
        slot = {std::move(captured).Value(), evidence, commands.size()};
        publication_ = publication.publicationRevision;
        latest_ = tick;
        bytes_ = retained + charge;
        return Evidence::Success(evidence);
    }

    /** @copydoc NetworkPhysicsPrediction::Inspect */
    Evidence NetworkPhysicsPrediction::Inspect(const NetworkPhysicsScope &current, Input::SimulationTick tick) const {
        const auto position = Position(current);
        if (position.HasError())
            return Evidence::Failure(position.ErrorValue());
        const auto &slot = slots_[tick % limits_.checkpoints];
        if (tick <= superseded_ || !slot.snapshot.IsValid() || slot.evidence.tick != tick || tick > position.Value().produced ||
            position.Value().produced - tick >= limits_.checkpoints)
            return Evidence::Failure(MakeError(NetworkErrors::MessageDeliveryExpired));
        return Evidence::Success(slot.evidence);
    }

    /** @copydoc NetworkPhysicsPrediction::AdmitCorrection */
    PositionResult NetworkPhysicsPrediction::AdmitCorrection(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world,
                                                             const NetworkPhysicsCorrection &correction,
                                                             std::optional<std::uint64_t> frame) {
        auto position = Position(current, &correction.receipt);
        if (position.HasError())
            return position;
        if (current != correction.scope || world.Identity() != current.world)
            return PositionResult::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        const auto tick = correction.receipt.throughTick;
        if (tick <= corrected_)
            return PositionResult::Failure(MakeError(NetworkErrors::MessageDeliveryDuplicate));
        if (frame) {
            if (*frame <= lastAttempt_)
                return PositionResult::Failure(MakeError(NetworkErrors::TransportBudgetCapacityExceeded));
            lastAttempt_ = *frame;
        }
        return position;
    }

    /** @copydoc NetworkPhysicsPrediction::ValidateAnchor */
    Result<void> NetworkPhysicsPrediction::ValidateAnchor(Physics::PhysicsWorld &world, std::uint64_t tick, std::uint64_t produced) const {
        const auto &anchor = slots_[tick % limits_.checkpoints];
        if (!anchor.snapshot.IsValid() || anchor.evidence.tick != tick)
            return Result<void>::Failure(MakeError(NetworkErrors::MessageDeliveryExpired));
        const auto publication = world.PublishedTick();
        const auto &live = slots_[latest_ % limits_.checkpoints];
        if (!live.snapshot.IsValid() || latest_ != produced || publication.completedTick != latest_ ||
            publication_ != publication.publicationRevision)
            return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        return Result<void>::Success();
    }

    /** @copydoc NetworkPhysicsPrediction::ValidateCorrection */
    Result<void> NetworkPhysicsPrediction::ValidateCorrection(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world,
                                                              const NetworkPhysicsCorrection &correction,
                                                              const CancellationToken &cancellation, std::optional<std::uint64_t> frame) {
        const auto position = AdmitCorrection(current, world, correction, frame);
        if (position.HasError())
            return Result<void>::Failure(position.ErrorValue());
        const auto tick = correction.receipt.throughTick;
        if (auto validated = ValidateAnchor(world, tick, position.Value().produced); validated.HasError())
            return validated;
        if (cancellation.IsCancellationRequested())
            return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldCancelled));
        // Current-only restores cannot consume a pending suffix. Reject before charging hash or decode work.
        if (!frame && (tick != latest_ || latest_ <= superseded_))
            return Result<void>::Failure(MakeError(NetworkErrors::MessageDeliveryOutOfOrder));
        if (correction.canonical.empty() || correction.canonical.size() > limits_.bytes ||
            ComputeSha256(correction.canonical) != correction.hash)
            return Result<void>::Failure(MakeError(NetworkErrors::MessageEnvelopeInvalid));
        return Result<void>::Success();
    }

    /** @copydoc NetworkPhysicsPrediction::Decode */
    Snapshot NetworkPhysicsPrediction::Decode(Physics::PhysicsWorld &world, const NetworkPhysicsCorrection &correction) const {
        const auto tick = correction.receipt.throughTick;
        auto decoded = world.DecodeStateSnapshot(correction.canonical);
        if (decoded.HasError())
            return decoded;
        const auto &anchor = slots_[tick % limits_.checkpoints];
        if (decoded.Value()->World().completedTick != tick || decoded.Value()->Compatibility() != anchor.snapshot->Compatibility())
            return Snapshot::Failure(MakeError(NetworkErrors::ReplicationDescriptorIncompatible));
        return decoded;
    }

    /** @copydoc NetworkPhysicsPrediction::RestoreCurrent */
    Evidence NetworkPhysicsPrediction::RestoreCurrent(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world,
                                                      const NetworkPhysicsCorrection &correction, const CancellationToken &cancellation,
                                                      const NetworkPhysicsDiagnosticTarget *diagnostics) {
        if (auto validated = ValidateCorrection(current, world, correction, cancellation); validated.HasError())
            return Evidence::Failure(std::move(validated).ErrorValue());
        auto decoded = Decode(world, correction);
        if (decoded.HasError())
            return Evidence::Failure(decoded.ErrorValue());
        const auto evidence = slots_[latest_ % limits_.checkpoints].evidence;
        auto published = Publish(world.PrepareStateRestore(std::move(decoded).Value(), cancellation));
        if (published.HasError())
            return Evidence::Failure(published.ErrorValue());
        ObservePublished(diagnostics, correction, evidence);
        corrected_ = latest_;
        Clear();
        return Evidence::Success(evidence);
    }

    /** @copydoc NetworkPhysicsPrediction::PrepareReplayFrames */
    std::optional<NetworkPhysicsRecovery> NetworkPhysicsPrediction::PrepareReplayFrames(Input::SimulationTick first,
                                                                                        std::span<Physics::PhysicsResimulationFrame> frames,
                                                                                        std::size_t &commands) const noexcept {
        const auto steps = latest_ - first;
        if (steps > frames.size())
            return NetworkPhysicsRecovery::TickLimit;
        commands = 0;
        for (std::size_t i{}; i < steps; ++i) {
            const auto tick = first + i + 1;
            const auto &slot = slots_[tick % limits_.checkpoints];
            if (slot.evidence.tick != tick || !slot.snapshot.IsValid())
                return NetworkPhysicsRecovery::HistoryExpired;
            if (slot.commands > limits_.replay->totalCommands - commands)
                return NetworkPhysicsRecovery::CommandLimit;
            frames[i] = {tick, Commands(tick).first(slot.commands)};
            commands += slot.commands;
        }
        return std::nullopt;
    }

    /** @copydoc NetworkPhysicsPrediction::Reconcile */
    Replay NetworkPhysicsPrediction::Reconcile(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world, std::uint64_t frame,
                                               const NetworkPhysicsCorrection &correction, const CancellationToken &cancellation,
                                               const NetworkPhysicsDiagnosticTarget *diagnostics) {
        if (!limits_.replay)
            return Replay::Failure(MakeError(NetworkErrors::ReplicationDescriptorIncompatible));
        const auto first = correction.receipt.throughTick;
        const auto recover = [&](NetworkPhysicsRecovery reason) {
            Shutdown();
            return Replay::Success({reason, first, latest_, 0});
        };
        auto validated = ValidateCorrection(current, world, correction, cancellation, frame);
        if (validated.HasError()) {
            if (validated.ErrorValue().code.Value() == NetworkErrors::MessageDeliveryExpired.code.Value())
                return recover(NetworkPhysicsRecovery::HistoryExpired);
            return Replay::Failure(validated.ErrorValue());
        }
        const auto &policy = *limits_.replay;
        std::array<Physics::PhysicsResimulationFrame, Physics::PhysicsResimulationRequest::MaximumTicks> frames{};
        std::size_t count{};
        if (const auto reason = PrepareReplayFrames(first, std::span{frames}.first(policy.ticks), count))
            return recover(*reason);
        auto decoded = Decode(world, correction);
        if (decoded.HasError())
            return Replay::Failure(decoded.ErrorValue());
        const auto steps = latest_ - first;
        const Physics::PhysicsResimulationRequest request{current.sceneGeneration, policy.fixedDelta, policy.ticks,
                                                          std::span{frames}.first(steps)};
        auto staged = steps ? world.PrepareStateResimulation(std::move(decoded).Value(), request, cancellation)
                            : world.PrepareStateRestore(std::move(decoded).Value(), cancellation);
        auto published = Publish(std::move(staged));
        if (published.HasError())
            return Replay::Failure(published.ErrorValue());
        if (first > superseded_)
            ObservePublished(diagnostics, correction, slots_[first % limits_.checkpoints].evidence);
        corrected_ = first;
        superseded_ = latest_;
        publication_ = world.PublishedTick().publicationRevision;
        // Pending slots retain only compatibility and command provenance. Their obsolete hashes cannot be inspected.
        for (std::size_t i{}; i < limits_.checkpoints; ++i) {
            auto &slot = slots_[i];
            if (slot.evidence.tick <= first) {
                bytes_ -= slot.evidence.bytes;
                slot = {};
            }
        }
        return Replay::Success({NetworkPhysicsRecovery::Published, first, latest_, count});
    }

    /** @brief Invalidate the predicted branch while retaining the fixed storage for subsequent ticks. */
    void NetworkPhysicsPrediction::Clear() noexcept {
        for (std::size_t i{}; i < limits_.checkpoints; ++i)
            slots_[i] = {};
        bytes_ = 0;
    }

    /** @brief Expire all retained owner leases even on the first read-only inspection after revocation. */
    void NetworkPhysicsPrediction::Retire() const noexcept {
        slots_.reset();
        commands_.reset();
    }

    /** @copydoc NetworkPhysicsPrediction::Shutdown */
    void NetworkPhysicsPrediction::Shutdown() noexcept {
        if (std::this_thread::get_id() != owner_)
            return;
        inputs_.reset();
        Retire();
    }
}  // namespace Horo::Network
