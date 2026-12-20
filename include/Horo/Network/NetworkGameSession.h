#pragma once

/**
 * @file NetworkGameSession.h
 * @brief Owner-thread player admission and initial synchronization for one authoritative world.
 */
#include "Horo/Network/NetworkInitialStateStream.h"
#include "Horo/Network/NetworkPlayerRoster.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

namespace Horo::Network {
    /** @brief Host-selected limits on the admission clock. Zero reconnect grace releases a slot immediately. */
    struct NetworkGameSessionLimits final {
        std::size_t players{};
        std::uint64_t initialTicks{};
        std::uint64_t reconnectTicks{};
    };

    /** @brief Local admission evidence. The host derives connection and generation from the authenticated route. */
    struct NetworkGamePlayer final {
        NetworkPlayerTicket ticket;
        ConnectionHandle connection;
        NetworkOperationGeneration generation;
        bool operator==(const NetworkGamePlayer &) const noexcept = default;
    };

    /** @brief A successful join permits only initial synchronization. */
    struct NetworkGameAdmission final {
        NetworkPlayerStatus status{NetworkPlayerStatus::Unavailable};
        std::optional<NetworkGamePlayer> player;
    };

    /** @brief First terminal cause retained after all game-owned child work has been cancelled. */
    enum class NetworkGameEnd : std::uint8_t {
        Stopped,
        WorldRetired,
        Drained,
        DrainExpired
    };

    /** @brief Fixed owner evidence. Forced counts synchronized slots still held when the deadline elapsed. */
    struct NetworkGameDrain final {
        std::uint64_t deadline{};
        std::size_t forced{};
    };

    /** @brief One non-seamless game generation. Peer and replication owners remain external. */
    class NetworkGameSession final : public std::enable_shared_from_this<NetworkGameSession> {
    public:
        /**
         * @brief Bind a fresh roster to a committed server world without retaining its object mapping.
         * @param session Unique host-issued game generation. Never reuse across restarts.
         * @param world Current authority lease at the host safe point.
         * @param limits Positive capacity and initial timeout, plus optional reconnect grace.
         * @param policy Host player admission policy.
         * @return Active owner or typed setup failure.
         */
        [[nodiscard]] static Result<std::shared_ptr<NetworkGameSession>> Start(NetworkSessionGeneration session,
                                                                               const ReplicationWorldReadLease &world,
                                                                               NetworkGameSessionLimits limits,
                                                                               std::shared_ptr<INetworkPlayerPolicy> policy);
        ~NetworkGameSession();
        NetworkGameSession(const NetworkGameSession &) = delete;
        NetworkGameSession &operator=(const NetworkGameSession &) = delete;

        /** @brief Admit a server-side peer or replace a disconnected player under the same verified principal.
         * @param endpoint Endpoint supplied by the session activation handler.
         * @param peer Exact activated peer. The transport owner retains it.
         * @param generation Current peer operation generation.
         * @param now Positive nondecreasing admission tick.
         * @param reconnect Reserved ticket, absent on first join.
         * @return Typed roster outcome and a fresh synchronization binding on success.
         */
        [[nodiscard]] NetworkGameAdmission Join(AdmissionEndpoint endpoint, const std::shared_ptr<PeerSessionLifecycle> &peer,
                                                NetworkOperationGeneration generation, std::uint64_t now,
                                                std::optional<NetworkPlayerTicket> reconnect = {});

        /** @brief Pin the cohort sent to this peer. A changed mapping requires a newer snapshot.
         * @param player Exact admitted player and route.
         * @param world Current committed authority mapping.
         * @param stamp Scope sent by the host's initial state stream.
         * @param now Current admission tick.
         * @return True for an accepted snapshot or exact retry.
         */
        [[nodiscard]] bool StageInitial(NetworkGamePlayer player, const ReplicationWorldReadLease &world, NetworkInitialStateStamp stamp,
                                        std::uint64_t now);
        /** @brief Admit an exact receipt after the reliable stream confirms publication.
         * @param player Binding from the authenticated sender.
         * @param world Current committed authority mapping.
         * @param stamp Validated initial receipt.
         * @param now Current admission tick.
         * @return True only for the current player, world and staged cohort.
         */
        [[nodiscard]] bool ConfirmInitial(NetworkGamePlayer player, const ReplicationWorldReadLease &world, NetworkInitialStateStamp stamp,
                                          std::uint64_t now);
        /** @brief Check gameplay admission. The host still validates object ownership for each operation.
         * @param player Binding from the authenticated sender.
         * @param world Current world lease for this operation.
         * @param now Current admission tick.
         * @return Job cancellation token only after synchronization. Recheck admission at execution.
         */
        [[nodiscard]] std::optional<CancellationToken> AdmitPlay(NetworkGamePlayer player, const ReplicationWorldReadLease &world,
                                                                 std::uint64_t now);
        /** @brief Cancel the exact player's work. Only confirmed players can retain a reservation.
         * @param player Disconnected binding.
         * @param now Current admission tick.
         * @return True once per admitted connection.
         */
        [[nodiscard]] bool Disconnect(NetworkGamePlayer player, std::uint64_t now);
        /** @brief Reap lost peers, unconfirmed joins and elapsed reservations at a network safe point.
         * @param now Current admission tick.
         * @return False after retirement or on an invalid clock, thread or callback.
         */
        [[nodiscard]] bool Advance(std::uint64_t now);
        /** @brief Close joins and reconnects before retiring incomplete streams. The deadline cannot move.
         * @param now Current positive admission tick.
         * @param deadline Absolute last tick, at or after now. Remaining play is cancelled at this tick.
         * @return True when started or repeated with the same deadline while still active.
         */
        [[nodiscard]] bool BeginDrain(std::uint64_t now, std::uint64_t deadline) noexcept;

        /** @brief Read owner evidence, retained through termination.
         * @return Deadline and forced slot count if draining started on this owner.
         */
        [[nodiscard]] std::optional<NetworkGameDrain> Drain() const noexcept {
            return std::this_thread::get_id() == owner_ ? drain_ : std::nullopt;
        }

        /** @brief End all game-owned work on the owner thread. Repeated stops preserve the first reason. */
        void Stop() noexcept;

        /** @brief Inspect the game at an owner safe point. @return First terminal cause, if any. */
        [[nodiscard]] std::optional<NetworkGameEnd> Terminal() const noexcept {
            return std::this_thread::get_id() == owner_ ? terminal_ : std::nullopt;
        }

    private:
        friend class NetworkPlayerHandoff;

        struct Player final {
            NetworkGamePlayer binding;
            CancellationSource jobs;
            std::uint64_t deadline{};
            NetworkInitialStateStamp initial{};
            std::uint64_t revision{};
            bool confirmed{};
        };

        NetworkGameSession(const ReplicationWorldReadLease &world, NetworkGameSessionLimits limits,
                           std::shared_ptr<NetworkPlayerRoster> roster);
        /** @brief Reject callbacks and clock regressions before mutating local state. */
        bool Enter(std::uint64_t now) noexcept;
        /** @brief Match both numeric identity and the exact local world lifetime. */
        bool Matches(const ReplicationWorldReadLease &world) const noexcept;
        /** @brief Select one exact slot occurrence. */
        Player *Find(NetworkGamePlayer player) noexcept;
        /** @brief Check the current peer, world and deadline without granting an object role. */
        Player *Resolve(NetworkGamePlayer player, const ReplicationWorldReadLease &world, std::uint64_t now);
        /** @brief Retire a lost peer or expired initial stream before accepting new work. */
        bool Retain(Player &player) noexcept;
        /** @brief Sweep player work separately from reservation expiry for typed reconnect outcomes. */
        void Reap() noexcept;
        /** @brief Cancel a departing player's work and apply grace only to a synchronized slot. */
        void Retire(Player &player) noexcept;
        /** @brief Complete at an owner safe point, outside any traversal of the slot array. */
        void CheckDrain() noexcept;
        /** @brief Latch one terminal reason before releasing children. */
        void Finish(NetworkGameEnd reason) noexcept;

        const std::thread::id owner_{std::this_thread::get_id()};
        ReplicationWorldActivationDescriptor world_;
        CancellationToken revoked_;
        NetworkGameSessionLimits limits_;
        std::shared_ptr<NetworkPlayerRoster> roster_;
        std::vector<std::optional<Player>> players_;
        std::uint64_t now_{};
        std::optional<NetworkGameEnd> terminal_;
        std::optional<NetworkGameDrain> drain_;
        bool admitting_{};
    };
}  // namespace Horo::Network
