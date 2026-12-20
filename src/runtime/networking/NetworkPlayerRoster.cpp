#include "Horo/Network/NetworkPlayerRoster.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

namespace Horo::Network {
    /** @brief An empty slot retains its revision so expired or released tickets can never alias a later occupant. */
    struct NetworkPlayerRoster::Entry final {
        std::uint64_t revision{};
        NetworkPrincipalId principal{};
        std::weak_ptr<PeerSessionLifecycle> peer{};
        ConnectionHandle connection{};
        NetworkOperationGeneration generation{};
        std::uint64_t deadline{};

        [[nodiscard]] bool Reusable() const noexcept {
            return !principal.IsValid() && revision != std::numeric_limits<std::uint64_t>::max();
        }

        [[nodiscard]] bool Conflicts(NetworkPrincipalId candidate, ConnectionHandle incoming) const noexcept {
            return principal == candidate || (principal.IsValid() && !deadline && connection.Slot() == incoming.Slot());
        }
    };

    namespace {
        /** @brief Preserve timeout classification when the session owner has already published the terminal reason. */
        NetworkPlayerStatus TerminalStatus(const PeerSessionTerminalSnapshot &terminal, NetworkOperationGeneration generation) {
            if (terminal.sessionGeneration != generation)
                return NetworkPlayerStatus::Stale;
            const bool timeout = terminal.failure && terminal.failure->Kind() == NetworkFailureKind::SessionTimedOut;
            return timeout || terminal.kind == PeerSessionTerminalKind::CredentialExpired ? NetworkPlayerStatus::TimedOut
                                                                                          : NetworkPlayerStatus::Rejected;
        }

        /** @brief Revalidate the exact originally authenticated session after a callback or on a live ticket lookup. */
        bool StillAdmitted(const std::weak_ptr<PeerSessionLifecycle> &original, ConnectionHandle connection,
                           NetworkOperationGeneration generation, NetworkPrincipalId principal, std::uint64_t now) {
            const auto peer = original.lock();
            return peer && peer->AdmitGameplay(connection, generation, now).HasValue() &&
                   peer->Authentication()->principal.principal == principal;
        }

        /** @brief Only the canonical active session can supply identity. No credentials enter policy or roster storage. */
        NetworkPlayerStatus CheckPeer(const PeerSessionLifecycle &peer, NetworkOperationGeneration generation, std::uint64_t now) {
            using enum NetworkPlayerStatus;
            if (const auto *terminal = peer.Terminal())
                return TerminalStatus(*terminal, generation);
            if (peer.State() != PeerSessionState::Active || !peer.Authentication())
                return Rejected;
            if (peer.Authentication()->sessionGeneration != generation)
                return Stale;
            if (now >= peer.ActivityDeadline())
                return TimedOut;
            return peer.AdmitGameplay(peer.Connection(), generation, now).HasValue() ? Accepted : Stale;
        }
    }  // namespace

    /** @copydoc NetworkPlayerRoster::Create */
    Result<std::shared_ptr<NetworkPlayerRoster>> NetworkPlayerRoster::Create(NetworkSessionGeneration session, std::size_t capacity,
                                                                             std::shared_ptr<INetworkPlayerPolicy> policy) {
        using Outcome = Result<std::shared_ptr<NetworkPlayerRoster>>;
        if (!session.IsValid() || !capacity || capacity > MaximumProtectedAdmissions || !policy)
            return Outcome::Failure(MakeError(NetworkErrors::AdmissionPolicyInvalid));
        try {
            return Outcome::Success(std::make_shared<NetworkPlayerRoster>(ConstructionKey{}, session, capacity, std::move(policy)));
        } catch (const std::bad_alloc &) {
            return Outcome::Failure(MakeError(NetworkErrors::AdmissionLimitExceeded));
        }
    }

    /** @copydoc NetworkPlayerRoster::NetworkPlayerRoster */
    NetworkPlayerRoster::NetworkPlayerRoster(ConstructionKey, NetworkSessionGeneration session, std::size_t capacity,
                                             std::shared_ptr<INetworkPlayerPolicy> policy)
        : session_(session), policy_(std::move(policy)), slots_(capacity) {}

    NetworkPlayerRoster::~NetworkPlayerRoster() = default;

    bool NetworkPlayerRoster::Available() const noexcept {
        return owner_ == std::this_thread::get_id() && policy_ && !deciding_;
    }

    bool NetworkPlayerRoster::Advance(std::uint64_t now) const noexcept {
        if (!Available() || !now || now < tick_)
            return false;
        tick_ = now;
        return true;
    }

    const NetworkPlayerRoster::Entry *NetworkPlayerRoster::Find(NetworkPlayerTicket ticket) const noexcept {
        if (ticket.session != session_ || !ticket.IsValid() || ticket.slot > slots_.size())
            return nullptr;
        const auto &entry = slots_[ticket.slot - 1];
        return entry.revision == ticket.revision && entry.principal.IsValid() ? &entry : nullptr;
    }

    NetworkPlayerStatus NetworkPlayerRoster::CheckReservation(NetworkPlayerTicket ticket, NetworkPrincipalId principal,
                                                              NetworkOperationGeneration generation) const noexcept {
        using enum NetworkPlayerStatus;
        const auto *reserved = Find(ticket);
        if (!reserved || !reserved->deadline || reserved->principal != principal)
            return Stale;
        if (tick_ >= reserved->deadline)
            return TimedOut;
        return generation > reserved->generation ? Accepted : Stale;
    }

    NetworkPlayerAdmission NetworkPlayerRoster::Select(NetworkPrincipalId principal, ConnectionHandle connection,
                                                       NetworkOperationGeneration generation,
                                                       std::optional<NetworkPlayerTicket> reconnect) noexcept {
        using enum NetworkPlayerStatus;
        // Classify a matching timeout before sweeping its reservation.
        const auto status = reconnect ? CheckReservation(*reconnect, principal, generation) : Accepted;
        Expire(tick_);
        if (status != Accepted)
            return {status};
        if (connection.Slot() >= generations_.size())
            return {Rejected};
        return SelectSlot(principal, connection, reconnect ? reconnect->slot : 0);
    }

    NetworkPlayerAdmission NetworkPlayerRoster::SelectSlot(NetworkPrincipalId principal, ConnectionHandle connection,
                                                           std::uint32_t reservedSlot) const noexcept {
        using enum NetworkPlayerStatus;
        auto slot = reservedSlot;
        // A later duplicate has priority over the first available slot.
        for (std::size_t index = 0; index < slots_.size(); ++index) {
            const auto &entry = slots_[index];
            if (index + 1 != reservedSlot && entry.Conflicts(principal, connection))
                return {Duplicate};
            if (!slot && entry.Reusable())
                slot = static_cast<std::uint32_t>(index + 1);
        }
        if (connection.Generation() <= generations_[connection.Slot()])
            return {Stale};
        if (!slot || slots_[slot - 1].revision == std::numeric_limits<std::uint64_t>::max())
            return {Full};
        return {Accepted, NetworkPlayerTicket{session_, slot, slots_[slot - 1].revision + 1}};
    }

    NetworkPlayerStatus NetworkPlayerRoster::Decide(NetworkPrincipalId principal) noexcept {
        const auto policy = policy_;
        deciding_ = true;
        auto decision = NetworkPlayerDecision::Rejected;
        try {
            decision = policy->Check(principal);
        } catch (...) {
            // Product exceptions must never publish a player or escape the admission callback.
            decision = NetworkPlayerDecision::Rejected;
        }
        deciding_ = false;
        if (!policy_)
            return NetworkPlayerStatus::Unavailable;
        if (decision == NetworkPlayerDecision::Allow)
            return NetworkPlayerStatus::Accepted;
        return decision == NetworkPlayerDecision::Banned ? NetworkPlayerStatus::Banned : NetworkPlayerStatus::Rejected;
    }

    /** @copydoc NetworkPlayerRoster::Admit */
    NetworkPlayerAdmission NetworkPlayerRoster::Admit(AdmissionEndpoint endpoint, const std::shared_ptr<PeerSessionLifecycle> &lifecycle,
                                                      NetworkOperationGeneration generation, std::uint64_t now,
                                                      std::optional<NetworkPlayerTicket> reconnect) noexcept {
        using enum NetworkPlayerStatus;
        if (!Available())
            return {Unavailable};
        if (endpoint != AdmissionEndpoint::Server || !lifecycle)
            return {Rejected};
        if (!Advance(now))
            return {Stale};
        if (const auto status = CheckPeer(*lifecycle, generation, now); status != Accepted)
            return {status};
        const auto principal = lifecycle->Authentication()->principal.principal;
        const auto connection = lifecycle->Connection();
        const auto candidate = Select(principal, connection, generation, reconnect);
        if (!candidate.ticket)
            return candidate;

        // Pin the roster but let policy release the peer. The caller's reference may also disappear during the callback.
        const std::weak_ptr original = lifecycle;
        [[maybe_unused]] const auto keepAlive = shared_from_this();
        if (const auto decision = Decide(principal); decision != Accepted)
            return {decision};
        if (!StillAdmitted(original, connection, generation, principal, now))
            return {Stale};
        const auto ticket = *candidate.ticket;
        slots_[ticket.slot - 1] = {ticket.revision, principal, original, connection, generation};
        generations_[connection.Slot()] = connection.Generation();
        return candidate;
    }

    /** @copydoc NetworkPlayerRoster::Disconnect */
    bool NetworkPlayerRoster::Disconnect(NetworkPlayerTicket ticket, std::uint64_t now, std::uint64_t graceTicks) noexcept {
        if (!Advance(now) || graceTicks > std::numeric_limits<std::uint64_t>::max() - now)
            return false;
        const auto *current = Find(ticket);
        if (!current || current->deadline)
            return false;
        if (!graceTicks)
            return Release(ticket);
        auto &slot = slots_[ticket.slot - 1];
        slot.peer.reset();
        slot.deadline = now + graceTicks;
        return true;
    }

    /** @copydoc NetworkPlayerRoster::Release */
    bool NetworkPlayerRoster::Release(NetworkPlayerTicket ticket) noexcept {
        if (!Available() || !Find(ticket))
            return false;
        slots_[ticket.slot - 1] = {ticket.revision};
        return true;
    }

    /** @copydoc NetworkPlayerRoster::SharesPeer */
    bool NetworkPlayerRoster::SharesPeer(NetworkPlayerTicket ticket, const NetworkPlayerRoster &other,
                                         NetworkPlayerTicket otherTicket) const noexcept {
        if (!Available() || !other.Available())
            return false;
        const auto *left = Find(ticket);
        const auto *right = other.Find(otherTicket);
        if (!left || !right || left->deadline || right->deadline || left->principal != right->principal)
            return false;
        const auto peer = left->peer.lock();
        return peer && peer == right->peer.lock();
    }

    /** @copydoc NetworkPlayerRoster::IsActive */
    bool NetworkPlayerRoster::IsActive(NetworkPlayerTicket ticket, std::uint64_t now) const noexcept {
        if (!Advance(now))
            return false;
        const auto *slot = Find(ticket);
        if (!slot || slot->deadline)
            return false;
        return StillAdmitted(slot->peer, slot->connection, slot->generation, slot->principal, now);
    }

    /** @copydoc NetworkPlayerRoster::Expire */
    void NetworkPlayerRoster::Expire(std::uint64_t now) noexcept {
        if (!Advance(now))
            return;
        for (auto &entry : slots_) {
            if (entry.deadline && now >= entry.deadline)
                entry = {entry.revision};
        }
    }

    /** @copydoc NetworkPlayerRoster::Shutdown */
    void NetworkPlayerRoster::Shutdown() noexcept {
        if (owner_ != std::this_thread::get_id() || !policy_)
            return;
        slots_.clear();
        policy_.reset();
    }

    /** @copydoc NetworkPlayerRoster::Size */
    std::size_t NetworkPlayerRoster::Size() const noexcept {
        if (owner_ != std::this_thread::get_id())
            return 0;
        return static_cast<std::size_t>(std::ranges::count_if(slots_, [](const Entry &entry) {
            return entry.principal.IsValid();
        }));
    }
}  // namespace Horo::Network
