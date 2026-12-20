#pragma once
/**
 * @file NetworkPlayerRoster.h
 * @brief Authority-owned player slots above authenticated transport sessions.
 */

#include "Horo/Network/NetworkAdmissionController.h"
#include "Horo/Network/ReplicationRoles.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

namespace Horo::Network {
    /** @brief Host-only reservation reference. Never a bearer credential, peer ID or gameplay object grant. */
    struct NetworkPlayerTicket final {
        NetworkSessionGeneration session; /**< Game lifetime, independent of world travel. */
        std::uint32_t slot{};             /**< One-based roster slot. */
        std::uint64_t revision{};         /**< Advances on reuse and reconnect, without wrapping. */

        /** @brief Checks representation only. @return Whether all three fields are assigned. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return session.IsValid() && slot && revision;
        }

        bool operator==(const NetworkPlayerTicket &) const noexcept = default;
    };

    /** @brief Product-owned admission decision for an authenticated principal. */
    enum class NetworkPlayerDecision : std::uint8_t {
        Allow,
        Banned,
        Rejected
    };

    /** @brief Synchronous host policy. Owns any account or platform integration outside the roster. */
    class INetworkPlayerPolicy {
    public:
        virtual ~INetworkPlayerPolicy() = default;
        /**
         * @brief Decide at the owner safe point, including on reconnect.
         * @param principal Opaque reference from the canonical authenticated session.
         * @return Explicit permission or a stable denial. Exceptions count as rejection.
         */
        [[nodiscard]] virtual NetworkPlayerDecision Check(NetworkPrincipalId principal) = 0;
    };

    /** @brief Stable outcomes without credential, platform or principal details. */
    enum class NetworkPlayerStatus : std::uint8_t {
        Accepted,
        Duplicate,
        Full,
        Banned,
        Rejected,
        TimedOut,
        Stale,
        Unavailable
    };

    /** @brief Only a successful admission publishes a slot reference. */
    struct NetworkPlayerAdmission final {
        NetworkPlayerStatus status{NetworkPlayerStatus::Rejected};
        std::optional<NetworkPlayerTicket> ticket{};
    };

    /**
     * @brief Bounded owner-thread roster for one game session and its canonical admission controller.
     * @details The host owns the peer lifetimes, detects terminal peers and chooses disconnect grace.
     * Calls use one monotonic admission clock. Travel within the game retains this roster.
     */
    class NetworkPlayerRoster final : public std::enable_shared_from_this<NetworkPlayerRoster> {
        class ConstructionKey final {
            friend class NetworkPlayerRoster;
            ConstructionKey() = default;
        };
        struct Entry;

    public:
        /**
         * @brief Preallocate all slots before issuing admission callbacks.
         * @param session Unique nonzero game generation.
         * @param capacity Slot count including reservations, at most MaximumProtectedAdmissions.
         * @param policy Non-null product policy, retained until shutdown.
         * @return Owner or a typed invalid-policy or capacity error.
         */
        [[nodiscard]] static Result<std::shared_ptr<NetworkPlayerRoster>> Create(NetworkSessionGeneration session, std::size_t capacity,
                                                                                 std::shared_ptr<INetworkPlayerPolicy> policy);
        /** @brief Factory-only construction with validated parameters. */
        NetworkPlayerRoster(ConstructionKey, NetworkSessionGeneration, std::size_t, std::shared_ptr<INetworkPlayerPolicy>);
        ~NetworkPlayerRoster();
        NetworkPlayerRoster(const NetworkPlayerRoster &) = delete;
        NetworkPlayerRoster &operator=(const NetworkPlayerRoster &) = delete;

        /**
         * @brief Admit an active inbound peer after a fresh product decision.
         * @param endpoint Trusted local direction from OnSessionActivated.
         * @param lifecycle Exact runtime owner. The roster retains only a weak reference.
         * @param generation Operation generation supplied by the same admission controller.
         * @param now Current positive owner tick.
         * @param reconnect Reserved ticket, requiring the same principal on a newer authenticated operation.
         * @return Stable result. A new ticket supersedes the former reference atomically.
         */
        [[nodiscard]] NetworkPlayerAdmission Admit(AdmissionEndpoint endpoint, const std::shared_ptr<PeerSessionLifecycle> &lifecycle,
                                                   NetworkOperationGeneration generation, std::uint64_t now,
                                                   std::optional<NetworkPlayerTicket> reconnect = {}) noexcept;

        /**
         * @brief Retire a peer even after its lifecycle expires.
         * @param ticket Exact active reference.
         * @param now Current owner tick.
         * @param graceTicks Reservation duration, zero for immediate release.
         * @return False on a stale ticket, invalid clock or overflowing deadline.
         */
        [[nodiscard]] bool Disconnect(NetworkPlayerTicket ticket, std::uint64_t now, std::uint64_t graceTicks) noexcept;
        /** @brief Drop an active slot or reservation. @param ticket Exact reference. @return True only on removal. */
        [[nodiscard]] bool Release(NetworkPlayerTicket ticket) noexcept;
        /** @brief Recheck live admission. @param ticket Exact reference. @param now Owner tick. @return True for an active peer. */
        [[nodiscard]] bool IsActive(NetworkPlayerTicket ticket, std::uint64_t now) const noexcept;
        /** @brief Free elapsed reservations only. @param now Current owner tick. */
        void Expire(std::uint64_t now) noexcept;
        /** @brief Cancel in-flight policy decisions and drop every slot. Repeated owner calls are harmless. */
        void Shutdown() noexcept;
        /** @brief Count occupied slots including reservations. @return Zero off the owner lane or after shutdown. */
        [[nodiscard]] std::size_t Size() const noexcept;

    private:
        friend class NetworkPlayerHandoff;
        /** @brief Match exact authenticated peer identity after both games have admitted play. */
        [[nodiscard]] bool SharesPeer(NetworkPlayerTicket ticket, const NetworkPlayerRoster &other,
                                      NetworkPlayerTicket otherTicket) const noexcept;
        [[nodiscard]] bool Available() const noexcept;
        [[nodiscard]] bool Advance(std::uint64_t now) const noexcept;
        [[nodiscard]] const Entry *Find(NetworkPlayerTicket ticket) const noexcept;
        [[nodiscard]] NetworkPlayerStatus CheckReservation(NetworkPlayerTicket ticket, NetworkPrincipalId principal,
                                                           NetworkOperationGeneration generation) const noexcept;
        [[nodiscard]] NetworkPlayerAdmission Select(NetworkPrincipalId principal, ConnectionHandle connection,
                                                    NetworkOperationGeneration generation,
                                                    std::optional<NetworkPlayerTicket> reconnect) noexcept;
        [[nodiscard]] NetworkPlayerAdmission SelectSlot(NetworkPrincipalId principal, ConnectionHandle connection,
                                                        std::uint32_t reservedSlot) const noexcept;
        [[nodiscard]] NetworkPlayerStatus Decide(NetworkPrincipalId principal) noexcept;

        const std::thread::id owner_{std::this_thread::get_id()};
        const NetworkSessionGeneration session_;
        std::shared_ptr<INetworkPlayerPolicy> policy_;
        std::vector<Entry> slots_;
        std::array<std::uint32_t, MaximumNetworkLifecycleConnections> generations_{};
        mutable std::uint64_t tick_{};
        bool deciding_{};
    };
}  // namespace Horo::Network
