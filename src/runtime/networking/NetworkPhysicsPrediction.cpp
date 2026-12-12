#include "Horo/Network/NetworkPhysicsPrediction.h"

#include "Horo/Network/NetworkErrors.h"

#include <new>
#include <utility>

namespace Horo::Network {
    namespace {
        using Timeline = Result<std::unique_ptr<NetworkPhysicsPrediction>>;
        using Evidence = Result<NetworkPhysicsEvidence>;
        using PositionResult = Result<NetworkPredictionPosition>;
        using Snapshot = Result<Physics::PhysicsStateSnapshotLease>;
    }  // namespace

    /** @copydoc NetworkPhysicsPrediction::NetworkPhysicsPrediction */
    NetworkPhysicsPrediction::NetworkPhysicsPrediction(const NetworkPhysicsScope &scope,
                                                       const std::shared_ptr<const NetworkInputHistory> &inputs,
                                                       NetworkPhysicsLimits limits, NetworkPredictionPosition activation)
        : scope_(scope), inputs_(inputs), limits_(limits), activation_(std::move(activation)),
          slots_(std::make_unique<Slot[]>(limits.checkpoints)), latest_(scope.grant.firstTick - 1), corrected_(latest_) {}

    /** @copydoc NetworkPhysicsPrediction::Create */
    Timeline NetworkPhysicsPrediction::Create(const NetworkPhysicsScope &scope, const std::shared_ptr<const NetworkInputHistory> &inputs,
                                              NetworkPhysicsLimits limits) {
        if (scope.closure != NetworkPredictionClosure::PhysicsOnly || !inputs || !scope.world.IsValid() || !scope.sceneGeneration ||
            scope.descriptor == Sha256Digest{})
            return Timeline::Failure(MakeError(NetworkErrors::ReplicationWorldInvalid));
        if (!limits.checkpoints || limits.checkpoints > MaximumNetworkInputWindow || !limits.bytes)
            return Timeline::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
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
        const auto ledger = inputs_.lock();
        if (!ledger || current != scope_)
            return PositionResult::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        auto position = ledger->PredictionPosition(current.grant, receipt);
        if (position.HasValue() && !activation_.SameActivation(position.Value()))
            return PositionResult::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        return position;
    }

    /** @copydoc NetworkPhysicsPrediction::Capture */
    Evidence NetworkPhysicsPrediction::Capture(const NetworkPhysicsScope &current, const Physics::PhysicsWorld &world) {
        const auto position = Position(current);
        if (position.HasError())
            return Evidence::Failure(position.ErrorValue());
        if (world.Identity() != current.world)
            return Evidence::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        const auto publication = world.PublishedTick();
        const auto tick = publication.completedTick;
        if (tick <= latest_ || tick - latest_ != 1 || position.Value().produced != tick || position.Value().retired >= tick)
            return Evidence::Failure(MakeError(NetworkErrors::MessageDeliveryOutOfOrder));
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
        slot = {std::move(captured).Value(), evidence, publication.publicationRevision};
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
        if (!slot.snapshot.IsValid() || slot.evidence.tick != tick || tick > position.Value().produced ||
            position.Value().produced - tick >= limits_.checkpoints)
            return Evidence::Failure(MakeError(NetworkErrors::MessageDeliveryExpired));
        return Evidence::Success(slot.evidence);
    }

    /** @brief Authenticate ownership and the receipt before spending decode work on an immutable owner snapshot. */
    Snapshot NetworkPhysicsPrediction::Decode(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world,
                                              const NetworkPhysicsCorrection &correction, const CancellationToken &cancellation) const {
        const auto position = Position(current, &correction.receipt);
        if (position.HasError())
            return Snapshot::Failure(position.ErrorValue());
        if (current != correction.scope || world.Identity() != current.world)
            return Snapshot::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        const auto tick = correction.receipt.throughTick;
        if (tick <= corrected_)
            return Snapshot::Failure(MakeError(NetworkErrors::MessageDeliveryDuplicate));
        const auto old = Inspect(current, tick);
        if (old.HasError())
            return Snapshot::Failure(old.ErrorValue());
        const auto publication = world.PublishedTick();
        const auto &live = slots_[latest_ % limits_.checkpoints];
        if (!live.snapshot.IsValid() || latest_ != position.Value().produced || publication.completedTick != latest_ ||
            live.publication != publication.publicationRevision)
            return Snapshot::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        if (cancellation.IsCancellationRequested())
            return Snapshot::Failure(MakeError(NetworkErrors::ReplicationWorldCancelled));
        if (correction.canonical.empty() || correction.canonical.size() > limits_.bytes ||
            ComputeSha256(correction.canonical) != correction.hash)
            return Snapshot::Failure(MakeError(NetworkErrors::MessageEnvelopeInvalid));
        auto decoded = world.DecodeStateSnapshot(correction.canonical);
        if (decoded.HasError())
            return decoded;
        if (decoded.Value()->World().completedTick != tick ||
            decoded.Value()->Compatibility() != slots_[tick % limits_.checkpoints].snapshot->Compatibility())
            return Snapshot::Failure(MakeError(NetworkErrors::ReplicationDescriptorIncompatible));
        return decoded;
    }

    /** @copydoc NetworkPhysicsPrediction::RestoreCurrent */
    Evidence NetworkPhysicsPrediction::RestoreCurrent(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world,
                                                      const NetworkPhysicsCorrection &correction, const CancellationToken &cancellation) {
        auto decoded = Decode(current, world, correction, cancellation);
        if (decoded.HasError())
            return Evidence::Failure(decoded.ErrorValue());
        if (correction.receipt.throughTick != latest_)
            return Evidence::Failure(MakeError(NetworkErrors::MessageDeliveryOutOfOrder));
        auto staged = world.PrepareStateRestore(std::move(decoded).Value(), cancellation);
        if (staged.HasError())
            return Evidence::Failure(staged.ErrorValue());
        auto candidate = std::move(staged).Value();
        const auto check = candidate.ValidatePublication();
        if (check.HasError())
            return Evidence::Failure(check.ErrorValue());
        const auto evidence = slots_[latest_ % limits_.checkpoints].evidence;
        candidate.Publish();
        corrected_ = latest_;
        Clear();
        return Evidence::Success(evidence);
    }

    /** @brief Invalidate the predicted branch while retaining the fixed storage for subsequent ticks. */
    void NetworkPhysicsPrediction::Clear() noexcept {
        for (std::size_t i{}; i < limits_.checkpoints; ++i)
            slots_[i] = {};
        bytes_ = 0;
    }

    /** @copydoc NetworkPhysicsPrediction::Shutdown */
    void NetworkPhysicsPrediction::Shutdown() noexcept {
        inputs_.reset();
        Clear();
    }
}  // namespace Horo::Network
