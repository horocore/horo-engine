#pragma once

/**
 * @file NetworkInputHistory.h
 * @brief Bounded tick-addressed gameplay input and cumulative server receipts.
 */

#include "Horo/Network/NetworkLifecycle.h"
#include "Horo/Network/ProtocolIdentity.h"
#include "Horo/Network/ReplicationRoles.h"
#include "Horo/Runtime/Input.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <thread>

namespace Horo::Network {
    struct NetworkInputStreamTag;
    /** @brief Non-zero authority-issued stream identity. Resync and reconnection require a fresh identity. */
    using NetworkInputStreamId = ReplicationIdentity<NetworkInputStreamTag, std::uint64_t>;

    /** @brief Current host evidence for one admitted player. Never reconstructed from a command packet. */
    struct NetworkInputGrant final {
        ReplicationRoleBinding binding;       /**< Current server or autonomous-client object publication. */
        ConnectionHandle connection;          /**< Local connection generation, never serialized. */
        NetworkOperationGeneration admission; /**< Host admission generation, including reactivation on the same connection. */
        NetworkPeerId remote;                 /**< Authenticated sender, the autonomous owner on server ingress. */
        NetworkInputStreamId stream;
        MessageSchemaId schema;            /**< Negotiated GameplayInputFrame v1 message schema. */
        Input::SimulationTick firstTick{}; /**< First scheduled tick, paired with producer sequence one. */

        bool operator==(const NetworkInputGrant &) const noexcept = default;
    };

    inline constexpr std::size_t MaximumNetworkInputWindow = 256;
    inline constexpr std::size_t MaximumNetworkInputBatch = 16;
    /** @brief Maximum v1 payload bytes, before envelope framing and transport protection. */
    inline constexpr std::size_t MaximumNetworkInputPacketBytes = 81 + 17 * MaximumNetworkInputBatch;

    /** @brief Fixed negotiated bounds in consecutive ticks. No history is constructed by default. */
    struct NetworkInputLimits final {
        std::size_t window{}; /**< Pending client ticks or server lookahead, 1..MaximumNetworkInputWindow. */
        std::size_t batch{};  /**< Frames in one send/resend, 1..min(window, MaximumNetworkInputBatch). */
    };

    /** @brief Client overflow discards the candidate ledger and requires a fresh authoritative stream. */
    enum class NetworkInputRecordStatus : std::uint8_t {
        Queued,
        ResyncRequired
    };

    /** @brief Single irreversible authority decision. Missing ticks supply neutral input, never a repeated edge. */
    struct NetworkInputDecision final {
        Input::GameplayInputFrame frame;
        std::uint64_t sequence{};
        bool missing{};
    };

    /** @brief Cumulative decision through one tick, including late/lost commands decided as neutral. */
    struct NetworkInputAcknowledgement final {
        Input::SimulationTick throughTick{};
        std::uint64_t sequence{};
        Input::SimulationTick latestMissingTick{}; /**< Zero until the first gap. */
        bool correctionRequired{};                 /**< A newly acknowledged tick used neutral input. */

        /** @brief Local ledger evidence. Never serialized or projected into debugger snapshots. */
        class Origin final {
            friend class NetworkInputHistory;
            friend struct NetworkInputAcknowledgement;

            NetworkInputGrant grant_{};
            std::optional<std::weak_ptr<const ReplicationRoleState>> role_;
            Input::SimulationTick previousTick_{};
            Input::SimulationTick throughTick_{};
            Input::SimulationTick latestMissingTick_{};
        };

        Origin origin{}; /**< Empty for manually constructed values. */

        /**
         * @brief Verifies an unmodified receipt without retaining its history.
         * @param grant Exact client grant at the comparison safe point.
         * @param previousSequence Cumulative sequence before the receipt, zero initially.
         * @return True only for decisions accepted by the matching client ledger at this prefix.
         * A role-bound receipt additionally requires the original live publication on its owner thread.
         */
        [[nodiscard]] bool AcceptedFor(const NetworkInputGrant &grant, std::uint64_t previousSequence) const noexcept;
    };

    /**
     * @brief Optional single-owner ledger for one server-granted player stream.
     * @details The host supplies current grant evidence at every safe point, authenticates the source
     * and controls send rate and envelope delivery. No device sampling, simulation or replay occurs here.
     * All operations run on the constructing thread. Packet buffers are borrowed only during a call.
     */
    class NetworkInputHistory final {
    public:
        /**
         * @brief Allocates the complete ring before activation.
         * @param grant Exact current peer, object, ownership and input stream.
         * @param limits Hard history and wire bounds.
         * @return Active owner or a typed grant, policy or allocation failure.
         */
        [[nodiscard]] static Result<NetworkInputHistory> Create(const NetworkInputGrant &grant, NetworkInputLimits limits);

        /**
         * @brief Creates a ledger that weakly observes the exact object role used for ownership commits.
         * @param grant Current player stream. The host still validates the admission on every call.
         * @param limits Hard history and wire bounds.
         * @param role Owner-thread authority state or local autonomous projection. Must match the entire grant binding.
         * @return Active ledger or a typed role, policy or allocation failure.
         * @details Staging does not affect the ledger. Commit of a new revision, shutdown or destruction invalidates
         * every pending command and receipt immediately. The next ledger operation releases the ring and reports
         * ReplicationWorldStale. Subsequent operations report MessageDeliveryTerminal. Start a fresh stream to resume.
         */
        [[nodiscard]] static Result<NetworkInputHistory> CreateBound(const NetworkInputGrant &grant, NetworkInputLimits limits,
                                                                     const std::shared_ptr<const ReplicationRoleState> &role);

        NetworkInputHistory(const NetworkInputHistory &) = delete;
        NetworkInputHistory &operator=(const NetworkInputHistory &) = delete;
        NetworkInputHistory(NetworkInputHistory &&) noexcept = default;
        NetworkInputHistory &operator=(NetworkInputHistory &&) noexcept = default;

        /**
         * @brief Stores a copy of the next contiguous canonical client frame.
         * @param current Current host grant.
         * @param frame One builder-produced command set in the negotiated fixed-tick domain.
         * @return Queued, terminal ResyncRequired on overflow, or a typed rejection with no change.
         */
        [[nodiscard]] Result<NetworkInputRecordStatus> Record(const NetworkInputGrant &current, Input::GameplayInputFrame frame);

        /**
         * @brief Encodes consecutive pending inputs up to the batch bound without retiring them.
         * @param current Current client grant.
         * @param firstTick First still-pending tick to send or resend.
         * @param output Caller-owned payload destination.
         * @return Written byte count or typed rejection without partial output.
         */
        [[nodiscard]] Result<std::size_t> EncodeBatch(const NetworkInputGrant &current, Input::SimulationTick firstTick,
                                                      std::span<std::byte> output) const;

        /**
         * @brief Atomically admits a batch in any arrival order. Decided ticks and exact duplicates are ignored.
         * @param current Current authority grant with authenticated caller.
         * @param payload Complete admitted command payload.
         * @return Newly admitted count or typed rejection of the whole batch.
         */
        [[nodiscard]] Result<std::size_t> ReceiveBatch(const NetworkInputGrant &current, std::span<const std::byte> payload);

        /**
         * @brief Decides exactly one server tick, closing it to all later arrivals.
         * @param current Current authority grant revalidated at consumption.
         * @param tick Exact next scheduled fixed tick.
         * @return Owned command or neutral fallback, or a typed rejection without advancing.
         */
        [[nodiscard]] Result<NetworkInputDecision> Consume(const NetworkInputGrant &current, Input::SimulationTick tick);

        /**
         * @brief Encodes the latest cumulative server decision. Retrying is idempotent.
         * @param current Current authority grant.
         * @param output Caller-owned payload destination.
         * @return Written byte count or typed rejection without partial output.
         */
        [[nodiscard]] Result<std::size_t> EncodeAcknowledgement(const NetworkInputGrant &current, std::span<std::byte> output) const;

        /**
         * @brief Retires only the validated cumulative prefix and reports new correction evidence.
         * @param current Current client grant with authenticated authority.
         * @param payload Complete admitted receipt payload.
         * @return Accepted receipt or typed rejection without changing history.
         */
        [[nodiscard]] Result<NetworkInputAcknowledgement> Acknowledge(const NetworkInputGrant &current, std::span<const std::byte> payload);

        /** @brief Permanently releases the ring. @return Success even on repeated shutdown, or typed affinity failure. */
        [[nodiscard]] Result<void> Shutdown();

    private:
        NetworkInputHistory(const NetworkInputGrant &grant, NetworkInputLimits limits);
        [[nodiscard]] Result<void> Check(const NetworkInputGrant &current, ReplicationExecutionRole expected) const;
        [[nodiscard]] Result<std::size_t> AdmitFrames(Input::SimulationTick first, std::size_t count, std::span<const std::byte> payload);
        [[nodiscard]] std::uint64_t Sequence(Input::SimulationTick tick) const noexcept;
        [[nodiscard]] std::size_t Index(Input::SimulationTick tick) const noexcept;

        std::thread::id owner_;
        NetworkInputGrant grant_;
        NetworkInputLimits limits_;
        std::optional<std::weak_ptr<const ReplicationRoleState>> role_;
        /** @brief Even a const send attempt must release invalidated storage before reading a frame. */
        mutable std::unique_ptr<Input::GameplayInputFrame[]> frames_;
        Input::SimulationTick retired_{};  /**< Last cumulative server decision on either end. */
        Input::SimulationTick produced_{}; /**< Last client tick recorded, including retired inputs. */
        Input::SimulationTick lastMissing_{};
    };
}  // namespace Horo::Network
