#pragma once

/**
 * @file NetworkPhysicsPrediction.h
 * @brief Optional checkpoint adapter for a single complete, independently qualified Physics prediction world.
 */

#include "Horo/Network/NetworkPredictionDiagnostics.h"
#include "Horo/Physics/PhysicsWorld.h"

#include <thread>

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

    /** @brief Work admitted for a single joined reconciliation per frame. Only state-independent input mappings qualify. */
    struct NetworkPhysicsReplayLimits final {
        static constexpr std::size_t MaximumCommandsPerTick = 256;
        Duration fixedDelta;
        std::uint32_t ticks{};         /**< Maximum correction age and maximum fixed steps per operation. */
        std::size_t commandsPerTick{}; /**< Preallocated per retained frame. Zero admits only autonomous solver steps. */
        std::size_t totalCommands{};   /**< Cumulative command work across the unacknowledged suffix. */
    };

    /** @brief Successful replay or a terminal recovery decision. Neither outcome grants simulation authority. */
    enum class NetworkPhysicsRecovery : std::uint8_t {
        Unavailable,
        Published,
        HistoryExpired,
        TickLimit,
        CommandLimit
    };

    /** @brief Replay bounds and work charged. On recovery no live tick was executed or published. */
    struct NetworkPhysicsReplayReport final {
        NetworkPhysicsRecovery outcome{};
        Input::SimulationTick authoritative{};
        Input::SimulationTick target{};
        std::size_t commands{};
    };

    /** @brief Owner-approved storage limits. The Physics snapshot pool must also admit scratch captures and decode. */
    struct NetworkPhysicsLimits final {
        std::size_t checkpoints{}; /**< One to MaximumNetworkInputWindow full post-commit ticks. */
        std::size_t bytes{};       /**< Aggregate retained snapshot payload capacity, including reserved replay commands. */
        std::optional<NetworkPhysicsReplayLimits> replay; /**< Omit to disable historical correction. */
    };

    /** @brief Exact output of the canonical state owner. Contains no checkpoint lease or mutable state. */
    struct NetworkPhysicsEvidence final {
        Input::SimulationTick tick{};
        Sha256Digest hash;
        std::size_t bytes{};
    };

    /**
     * @brief Optional local observer of one correction, borrowed only until the joined call returns.
     * @pre The host must map a real descriptor field whose canonical value is this complete world snapshot.
     * Supply its already measured absolute error at the confirmed tick. Omit if the schema has no such field.
     */
    struct NetworkPhysicsDiagnosticTarget final {
        const NetworkPredictionDiagnostics &collector;
        FieldId field;
        std::uint64_t previousSequence{};     /**< Previous cumulative decision, zero at stream start. */
        std::uint64_t correctionMicrounits{}; /**< Magnitude in millionths of the field's declared unit. */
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
         * @param commands With replay enabled, the canonical commands derived from this input in owner order, copied by value.
         * @return Digest and byte charge, or failure without evicting the previous checkpoint.
         */
        [[nodiscard]] Result<NetworkPhysicsEvidence> Capture(const NetworkPhysicsScope &current, const Physics::PhysicsWorld &world,
                                                             std::span<const Physics::PhysicsStructuralCommand> commands = {});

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
         * @param diagnostics Optional local field mapping. Diagnostic refusal never affects publication.
         * @return Pre-correction evidence, or an error without changing the live world.
         */
        [[nodiscard]] Result<NetworkPhysicsEvidence> RestoreCurrent(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world,
                                                                    const NetworkPhysicsCorrection &correction,
                                                                    const CancellationToken &cancellation = {},
                                                                    const NetworkPhysicsDiagnosticTarget *diagnostics = nullptr);

        /** @brief Stage an authoritative cut plus exactly the unacknowledged commands and publish only the final tick.
         * @pre No external effects or state-dependent command mapping may participate.
         * @param current Exact qualified host scope.
         * @param world Unchanged live publication.
         * @param frame Positive monotonic host frame ordinal. At most one replay attempt is charged per frame.
         * @param correction Authenticated owner bytes and latest matching receipt.
         * @param cancellation Owner cancellation gate.
         * @param diagnostics Optional local field mapping. Diagnostic refusal never affects publication.
         * @return Published work or a terminal recovery reason requiring a fresh full resync. Errors never publish partial state.
         */
        [[nodiscard]] Result<NetworkPhysicsReplayReport> Reconcile(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world,
                                                                   std::uint64_t frame, const NetworkPhysicsCorrection &correction,
                                                                   const CancellationToken &cancellation = {},
                                                                   const NetworkPhysicsDiagnosticTarget *diagnostics = nullptr);

        /** @brief At the ownership fence, return revoked checkpoint capacity before activating the next session.
         * @return Success for the original committed role, including while a transfer is only staged. A terminal
         * ledger or role change retires all history. A wrong-thread probe cannot invalidate the activation.
         */
        [[nodiscard]] Result<void> RefreshAuthority();

        /** @brief Release every retained lease at the owner safe point. The input owner remains independent. */
        void Shutdown() noexcept;

    private:
        struct Slot final {
            Physics::PhysicsStateSnapshotLease snapshot;
            NetworkPhysicsEvidence evidence;
            std::size_t commands{};
        };

        NetworkPhysicsPrediction(const NetworkPhysicsScope &scope, const std::shared_ptr<const NetworkInputHistory> &inputs,
                                 NetworkPhysicsLimits limits, NetworkPredictionPosition activation);
        [[nodiscard]] Result<NetworkPredictionPosition> Position(const NetworkPhysicsScope &current,
                                                                 const NetworkInputAcknowledgement *receipt = nullptr) const;
        /** @brief Match the live activation and receipt before charging one replay attempt. */
        [[nodiscard]] Result<NetworkPredictionPosition> AdmitCorrection(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world,
                                                                        const NetworkPhysicsCorrection &correction,
                                                                        std::optional<std::uint64_t> frame);
        /** @brief Check the retained correction anchor and latest world publication without decoding the payload. */
        [[nodiscard]] Result<void> ValidateAnchor(Physics::PhysicsWorld &world, std::uint64_t tick, std::uint64_t produced) const;
        /** @brief Validate the receipt, live branch, cancellation and payload hash before replay planning. */
        [[nodiscard]] Result<void> ValidateCorrection(const NetworkPhysicsScope &current, Physics::PhysicsWorld &world,
                                                      const NetworkPhysicsCorrection &correction, const CancellationToken &cancellation,
                                                      std::optional<std::uint64_t> frame = {});
        /** @brief Decode the validated envelope only when the requested work fits the operation budget. */
        [[nodiscard]] Result<Physics::PhysicsStateSnapshotLease> Decode(Physics::PhysicsWorld &world,
                                                                        const NetworkPhysicsCorrection &correction) const;
        /** @brief Gather the entire pending suffix or return its terminal recovery reason without acquiring a snapshot. */
        [[nodiscard]] std::optional<NetworkPhysicsRecovery> PrepareReplayFrames(Input::SimulationTick first,
                                                                                std::span<Physics::PhysicsResimulationFrame> frames,
                                                                                std::size_t &commands) const noexcept;
        [[nodiscard]] std::span<Physics::PhysicsStructuralCommand> Commands(Input::SimulationTick tick) const noexcept;
        void Clear() noexcept;
        void Retire() const noexcept;

        std::thread::id owner_{std::this_thread::get_id()};
        NetworkPhysicsScope scope_;
        std::weak_ptr<const NetworkInputHistory> inputs_;
        NetworkPhysicsLimits limits_;
        NetworkPredictionPosition activation_;
        mutable std::unique_ptr<Slot[]> slots_;
        mutable std::unique_ptr<Physics::PhysicsStructuralCommand[]> commands_;
        std::uint64_t publication_{};
        std::uint64_t lastAttempt_{};
        Input::SimulationTick superseded_{};
        std::size_t bytes_{};
        Input::SimulationTick latest_{};
        Input::SimulationTick corrected_{};
    };
}  // namespace Horo::Network
