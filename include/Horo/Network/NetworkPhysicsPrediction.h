#pragma once

/**
 * @file NetworkPhysicsPrediction.h
 * @brief Optional checkpoint adapter for a single complete, independently qualified Physics prediction world.
 */

#include "Horo/Network/NetworkInputHistory.h"
#include "Horo/Physics/PhysicsWorld.h"

namespace Horo::Network {
    /** @brief Explicit host qualification. Composite games need an aggregate restore owner. */
    enum class NetworkPredictionClosure : std::uint8_t {
        Unavailable,
        PhysicsOnly,
        Composite
    };

    /** @brief Host evidence from a negotiated descriptor, local world and exact autonomous grant, never packet layout. */
    struct NetworkPhysicsScope final {
        NetworkInputGrant grant;
        Physics::PhysicsWorldId world;
        std::uint64_t sceneGeneration{};
        Sha256Digest descriptor; /**< Includes the negotiated provider set, determinism profile and revision. */
        NetworkPredictionClosure closure{};
        bool operator==(const NetworkPhysicsScope &) const noexcept = default;
    };

    /** @brief Owner-approved storage limits. The Physics snapshot pool must also admit scratch captures and decode. */
    struct NetworkPhysicsLimits final {
        std::size_t checkpoints{}; /**< One to MaximumNetworkInputWindow full post-commit ticks. */
        std::size_t bytes{};       /**< Aggregate retained snapshot payload capacity, excluding the separately bounded owner pool. */
    };

    /** @brief Exact output of the canonical state owner. Contains no checkpoint lease or mutable state. */
    struct NetworkPhysicsEvidence final {
        Input::SimulationTick tick{};
        Sha256Digest hash;
        std::size_t bytes{};
    };

    /** @brief Host-authenticated authoritative state. The digest is an integrity check, never an authentication mechanism. */
    struct NetworkPhysicsCorrection final {
        NetworkPhysicsScope scope;
        NetworkInputAcknowledgement receipt;
        Sha256Digest hash;
        std::span<const std::byte> canonical; /**< Borrowed PhysicsStateSnapshot::Bytes for exactly receipt.throughTick. */
    };

    /**
     * @brief Single-owner, fixed-capacity history for an autonomous client whose entire predicted state is one Physics world.
     * @pre The host must qualify this complete closure. Games needing Character, Gameplay or other providers require
     * an aggregate owner and cannot use this adapter to publish a partial restore. No solver or world is retained.
     */
    class NetworkPhysicsPrediction final {
    public:
        NetworkPhysicsPrediction(const NetworkPhysicsPrediction &) = delete;
        NetworkPhysicsPrediction &operator=(const NetworkPhysicsPrediction &) = delete;
        /** @brief Allocate one optional timeline for the life of a bound input ledger.
         * @param scope Frozen host grant, world and descriptor identity.
         * @param inputs Live ledger from CreateBound. Retained weakly and never replaced within this activation.
         * @param limits Hard slot and payload bounds.
         * @return Fresh owner or typed rejection before activation.
         */
        [[nodiscard]] static Result<std::unique_ptr<NetworkPhysicsPrediction>> Create(
            const NetworkPhysicsScope &scope, const std::shared_ptr<const NetworkInputHistory> &inputs, NetworkPhysicsLimits limits);

        /** @brief Capture the latest produced input tick after the corresponding world commit.
         * @param current Live scope.
         * @param world Joined local prediction world.
         * @return Digest and byte charge, or failure without evicting the previous checkpoint.
         */
        [[nodiscard]] Result<NetworkPhysicsEvidence> Capture(const NetworkPhysicsScope &current, const Physics::PhysicsWorld &world);

        /** @brief Read bounded comparison evidence without extending snapshot retention.
         * @param current Live scope.
         * @param tick Exact post-commit tick.
         * @return Digest or typed rejection for a stale activation or evicted checkpoint.
         */
        [[nodiscard]] Result<NetworkPhysicsEvidence> Inspect(const NetworkPhysicsScope &current, Input::SimulationTick tick) const;

        /** @brief Apply an exact current-tick correction only. Earlier ticks require bounded replay.
         * @param current Live scope from the joined owner fence.
         * @param world Exact prediction world, unchanged since capture.
         * @param correction Authenticated immutable bytes and matching input receipt.
         * @param cancellation Owner cancellation gate.
         * @return Pre-correction evidence, or an error without changing the live world.
         */
        [[nodiscard]] Result<NetworkPhysicsEvidence> RestoreCurrent(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world,
                                                                    const NetworkPhysicsCorrection &correction,
                                                                    const CancellationToken &cancellation = {});

        /** @brief Release every retained lease at the owner safe point. The input owner remains independent. */
        void Shutdown() noexcept;

    private:
        struct Slot final {
            Physics::PhysicsStateSnapshotLease snapshot;
            NetworkPhysicsEvidence evidence;
            std::uint64_t publication{};
        };

        NetworkPhysicsPrediction(const NetworkPhysicsScope &scope, const std::shared_ptr<const NetworkInputHistory> &inputs,
                                 NetworkPhysicsLimits limits, NetworkPredictionPosition activation);
        [[nodiscard]] Result<NetworkPredictionPosition> Position(const NetworkPhysicsScope &current,
                                                                 const NetworkInputAcknowledgement *receipt = nullptr) const;
        [[nodiscard]] Result<Physics::PhysicsStateSnapshotLease> Decode(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world,
                                                                        const NetworkPhysicsCorrection &correction,
                                                                        const CancellationToken &cancellation) const;
        void Clear() noexcept;

        NetworkPhysicsScope scope_;
        std::weak_ptr<const NetworkInputHistory> inputs_;
        NetworkPhysicsLimits limits_;
        NetworkPredictionPosition activation_;
        std::unique_ptr<Slot[]> slots_;
        std::size_t bytes_{};
        Input::SimulationTick latest_{};
        Input::SimulationTick corrected_{};
    };
}  // namespace Horo::Network
