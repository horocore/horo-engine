#include "Horo/Network/NetworkGameSession.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

namespace Horo::Network {
    /** @copydoc NetworkGameSession::Start */
    Result<std::shared_ptr<NetworkGameSession>> NetworkGameSession::Start(NetworkSessionGeneration session,
                                                                          const ReplicationWorldReadLease &world,
                                                                          NetworkGameSessionLimits limits,
                                                                          std::shared_ptr<INetworkPlayerPolicy> policy) {
        using Outcome = Result<std::shared_ptr<NetworkGameSession>>;
        if (!world.IsValid() || !world.HasCurrentMapping() || !limits.initialTicks)
            return Outcome::Failure(MakeError(NetworkErrors::ReplicationWorldInvalid));
        if (!world.Capabilities().publishAuthority)
            return Outcome::Failure(MakeError(NetworkErrors::ReplicationAuthorityDenied));
        auto roster = NetworkPlayerRoster::Create(session, limits.players, std::move(policy));
        if (roster.HasError())
            return Outcome::Failure(std::move(roster).ErrorValue());
        try {
            return Outcome::Success(std::shared_ptr<NetworkGameSession>(new NetworkGameSession(world, limits, std::move(roster).Value())));
        } catch (const std::bad_alloc &) {
            return Outcome::Failure(MakeError(NetworkErrors::ReplicationWorldCapacityExceeded));
        }
    }

    /** @brief Retain world lifetime evidence without pinning a mapping snapshot. */
    NetworkGameSession::NetworkGameSession(const ReplicationWorldReadLease &world, NetworkGameSessionLimits limits,
                                           std::shared_ptr<NetworkPlayerRoster> roster)
        : world_(world.Descriptor()), revoked_(world.Cancellation()), limits_(limits), roster_(std::move(roster)),
          players_(limits.players) {}

    NetworkGameSession::~NetworkGameSession() {
        Finish(NetworkGameEnd::Stopped);
    }

    /** @copydoc NetworkGameSession::Enter */
    bool NetworkGameSession::Enter(std::uint64_t now) noexcept {
        if (std::this_thread::get_id() != owner_ || terminal_ || admitting_ || !now || now < now_)
            return false;
        if (revoked_.IsCancellationRequested()) {
            Finish(NetworkGameEnd::WorldRetired);
            return false;
        }
        now_ = now;
        if (drain_ && now >= drain_->deadline) {
            Reap();
            CheckDrain();
        }
        return !terminal_;
    }

    /** @copydoc NetworkGameSession::Matches */
    bool NetworkGameSession::Matches(const ReplicationWorldReadLease &world) const noexcept {
        return world.HasCurrentMapping() && world.Cancellation() == revoked_ && world.Descriptor() == world_;
    }

    /** @copydoc NetworkGameSession::Join */
    NetworkGameAdmission NetworkGameSession::Join(AdmissionEndpoint endpoint, const std::shared_ptr<PeerSessionLifecycle> &peer,
                                                  NetworkOperationGeneration generation, std::uint64_t now,
                                                  std::optional<NetworkPlayerTicket> reconnect) {
        if (!peer || limits_.initialTicks > std::numeric_limits<std::uint64_t>::max() - now || !Enter(now) || drain_)
            return {};
        // Allocate before admission. No allocation or callback can split roster and game publication.
        std::optional<CancellationSource> jobs;
        try {
            jobs.emplace(revoked_);
        } catch (const std::bad_alloc &) {
            return {};
        }
        Reap();
        [[maybe_unused]] const auto keepAlive = shared_from_this();
        const auto roster = roster_;
        // Policy can release the transport owner. Never read its borrowed peer after admission.
        const auto connection = peer->Connection();
        admitting_ = true;
        const auto admission = roster->Admit(endpoint, peer, generation, now, reconnect);
        admitting_ = false;
        if (!Enter(now))
            return {};
        if (!admission.ticket)
            return {admission.status, {}};
        const NetworkGamePlayer binding{*admission.ticket, connection, generation};
        players_[binding.ticket.slot - 1].emplace(Player{binding, std::move(*jobs), now + limits_.initialTicks});
        return {NetworkPlayerStatus::Accepted, binding};
    }

    /** @copydoc NetworkGameSession::Find */
    NetworkGameSession::Player *NetworkGameSession::Find(NetworkGamePlayer player) noexcept {
        const auto slot = player.ticket.slot;
        if (!slot || slot > players_.size())
            return nullptr;
        auto &entry = players_[slot - 1];
        return entry && entry->binding == player ? &*entry : nullptr;
    }

    /** @copydoc NetworkGameSession::Resolve */
    NetworkGameSession::Player *NetworkGameSession::Resolve(NetworkGamePlayer player, const ReplicationWorldReadLease &world,
                                                            std::uint64_t now) {
        if (!Enter(now) || !Matches(world))
            return nullptr;
        auto *entry = Find(player);
        if (entry && Retain(*entry))
            return entry;
        CheckDrain();
        return nullptr;
    }

    /** @copydoc NetworkGameSession::Retain */
    bool NetworkGameSession::Retain(Player &player) noexcept {
        const bool synchronizing = !drain_ && now_ < player.deadline;
        if ((player.confirmed || synchronizing) && roster_->IsActive(player.binding.ticket, now_))
            return true;
        Retire(player);
        return false;
    }

    /** @copydoc NetworkGameSession::Reap */
    void NetworkGameSession::Reap() noexcept {
        for (auto &entry : players_)
            if (entry)
                (void)Retain(*entry);
    }

    /** @copydoc NetworkGameSession::StageInitial */
    bool NetworkGameSession::StageInitial(NetworkGamePlayer player, const ReplicationWorldReadLease &world, NetworkInitialStateStamp stamp,
                                          std::uint64_t now) {
        auto *entry = Resolve(player, world, now);
        if (!entry || entry->confirmed || !stamp.tick || stamp.session != world_.session || stamp.authority != world_.authority)
            return false;
        if (stamp.tick <= entry->initial.tick)
            return stamp == entry->initial && entry->revision == world.MappingRevision();
        entry->initial = stamp;
        entry->revision = world.MappingRevision();
        return true;
    }

    /** @copydoc NetworkGameSession::ConfirmInitial */
    bool NetworkGameSession::ConfirmInitial(NetworkGamePlayer player, const ReplicationWorldReadLease &world,
                                            NetworkInitialStateStamp stamp, std::uint64_t now) {
        auto *entry = Resolve(player, world, now);
        if (!entry || !stamp.tick || stamp != entry->initial || entry->revision != world.MappingRevision())
            return false;
        entry->confirmed = true;
        return true;
    }

    /** @copydoc NetworkGameSession::AdmitPlay */
    std::optional<CancellationToken> NetworkGameSession::AdmitPlay(NetworkGamePlayer player, const ReplicationWorldReadLease &world,
                                                                   std::uint64_t now) {
        const auto *entry = Resolve(player, world, now);
        if (!entry || !entry->confirmed)
            return std::nullopt;
        return entry->jobs.Token();
    }

    /** @copydoc NetworkGameSession::Retire */
    void NetworkGameSession::Retire(Player &player) noexcept {
        player.jobs.RequestCancellation();
        const auto ticket = player.binding.ticket;
        if (drain_ || !player.confirmed || !limits_.reconnectTicks || !roster_->Disconnect(ticket, now_, limits_.reconnectTicks))
            (void)roster_->Release(ticket);
        players_[ticket.slot - 1].reset();
    }

    /** @copydoc NetworkGameSession::Disconnect */
    bool NetworkGameSession::Disconnect(NetworkGamePlayer player, std::uint64_t now) {
        if (!Enter(now))
            return false;
        auto *entry = Find(player);
        if (!entry)
            return false;
        Retire(*entry);
        CheckDrain();
        return true;
    }

    /** @copydoc NetworkGameSession::Advance */
    bool NetworkGameSession::Advance(std::uint64_t now) {
        if (!Enter(now))
            return false;
        roster_->Expire(now);
        Reap();
        CheckDrain();
        return !terminal_;
    }

    /** @copydoc NetworkGameSession::BeginDrain */
    bool NetworkGameSession::BeginDrain(std::uint64_t now, std::uint64_t deadline) noexcept {
        // A late retry must observe expiry. An invalid first request must not advance the clock.
        if (const auto active = Drain())
            return Enter(now) && active->deadline == deadline;
        if (deadline < now || !Enter(now))
            return false;
        drain_ = NetworkGameDrain{deadline};
        Reap();
        CheckDrain();
        return true;
    }

    /** @copydoc NetworkGameSession::CheckDrain */
    void NetworkGameSession::CheckDrain() noexcept {
        if (!drain_)
            return;
        const auto remaining = std::ranges::count_if(players_, [](const auto &entry) {
            return entry.has_value();
        });
        if (!remaining) {
            Finish(NetworkGameEnd::Drained);
        } else if (now_ >= drain_->deadline) {
            drain_->forced = static_cast<std::size_t>(remaining);
            Finish(NetworkGameEnd::DrainExpired);
        }
    }

    /** @copydoc NetworkGameSession::Finish */
    void NetworkGameSession::Finish(NetworkGameEnd reason) noexcept {
        if (terminal_)
            return;
        terminal_ = reason;
        for (auto &entry : players_)
            if (entry)
                entry->jobs.RequestCancellation();
        players_.clear();
        roster_->Shutdown();
        roster_.reset();
        revoked_ = {};
    }

    /** @copydoc NetworkGameSession::Stop */
    void NetworkGameSession::Stop() noexcept {
        if (std::this_thread::get_id() == owner_)
            Finish(revoked_.IsCancellationRequested() ? NetworkGameEnd::WorldRetired : NetworkGameEnd::Stopped);
    }
}  // namespace Horo::Network
