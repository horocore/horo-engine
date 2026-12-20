/**
 * @file NetworkPlayerHandoff.cpp
 * @brief Owner-lane overlap checks and one-shot player state copy.
 */
#include "Horo/Network/NetworkPlayerHandoff.h"

#include <algorithm>
#include <utility>

namespace Horo::Network {
    namespace {
        /** @brief Match semantic types explicitly, independently of variant or enum ordering. */
        bool Matches(ReplicationValueKind kind, const NetworkPlayerHandoffValue &value) noexcept {
            switch (kind) {
                case ReplicationValueKind::Boolean:
                    return std::holds_alternative<bool>(value);
                case ReplicationValueKind::SignedInteger:
                    return std::holds_alternative<std::int64_t>(value);
                case ReplicationValueKind::UnsignedInteger:
                    return std::holds_alternative<std::uint64_t>(value);
                default:
                    return false;
            }
        }

        /** @brief Enforce a canonical nonempty declaration before touching either admission clock. */
        bool Valid(NetworkPlayerHandoffDescriptor descriptor, std::span<const NetworkPlayerHandoffValue> values) noexcept {
            if (!descriptor.schema.IsValid() || !descriptor.version.IsValid() || values.empty() ||
                values.size() > NetworkPlayerHandoff::MaximumFields || descriptor.fields.size() != values.size())
                return false;
            FieldId previous;
            for (std::size_t i = 0; i < values.size(); ++i) {
                const auto field = descriptor.fields[i];
                if (field.id <= previous || !Matches(field.kind, values[i]))
                    return false;
                previous = field.id;
            }
            return true;
        }

        /** @brief Require independent world generations and one continuous transport admission. */
        bool DistinctGames(NetworkPlayerHandoffEndpoint source, NetworkPlayerHandoffEndpoint target) noexcept {
            if (source.player.ticket.session == target.player.ticket.session || source.player.connection != target.player.connection ||
                source.player.generation != target.player.generation)
                return false;
            if (!source.world.HasCurrentMapping() || !target.world.HasCurrentMapping())
                return false;
            const auto &a = source.world.Descriptor();
            const auto &b = target.world.Descriptor();
            return a.scene != b.scene && a.session != b.session && a.authority != b.authority;
        }
    }  // namespace

    /** @copydoc NetworkPlayerHandoff::Capture */
    std::optional<NetworkPlayerHandoff::Pair> NetworkPlayerHandoff::Capture(NetworkPlayerHandoffEndpoint source,
                                                                            NetworkPlayerHandoffEndpoint target, std::uint64_t now) {
        if (source.game.Drain() || target.game.Drain() || !DistinctGames(source, target))
            return std::nullopt;
        const auto outgoing = source.game.AdmitPlay(source.player, source.world, now);
        if (!outgoing || outgoing->IsCancellationRequested())
            return std::nullopt;
        const auto incoming = target.game.AdmitPlay(target.player, target.world, now);
        if (!incoming || incoming->IsCancellationRequested())
            return std::nullopt;
        if (!source.game.roster_->SharesPeer(source.player.ticket, *target.game.roster_, target.player.ticket))
            return std::nullopt;
        return Pair{{source.player, *outgoing, source.world.MappingRevision()}, {target.player, *incoming, target.world.MappingRevision()}};
    }

    /** @copydoc NetworkPlayerHandoff::Prepare */
    bool NetworkPlayerHandoff::Prepare(NetworkPlayerHandoffEndpoint source, NetworkPlayerHandoffEndpoint target,
                                       NetworkPlayerHandoffDescriptor descriptor, std::span<const NetworkPlayerHandoffValue> values,
                                       std::uint64_t now, std::uint64_t deadline, CancellationToken cancel) {
        if (std::this_thread::get_id() != owner_ || std::exchange(started_, true))
            return false;
        if (!now || now >= deadline || cancel.IsCancellationRequested() || !Valid(descriptor, values))
            return false;
        const auto pair = Capture(source, target, now);
        if (!pair)
            return false;
        pending_.emplace(Pending{*pair, now, deadline, std::move(cancel), descriptor.schema, descriptor.version, values.size()});
        std::ranges::copy(descriptor.fields, pending_->fields.begin());
        std::ranges::copy(values, pending_->values.begin());
        return true;
    }

    /** @copydoc NetworkPlayerHandoff::Pending::Matches */
    bool NetworkPlayerHandoff::Pending::Matches(NetworkPlayerHandoffDescriptor expected, std::size_t extent) const noexcept {
        return extent == count && expected.schema == schema && expected.version == version &&
               std::ranges::equal(expected.fields, std::span(fields).first(count));
    }

    /** @copydoc NetworkPlayerHandoff::Take */
    bool NetworkPlayerHandoff::Take(NetworkPlayerHandoffEndpoint source, NetworkPlayerHandoffEndpoint target,
                                    NetworkPlayerHandoffDescriptor expected, std::span<NetworkPlayerHandoffValue> output, std::uint64_t now,
                                    Runtime::RuntimePhase phase) {
        if (std::this_thread::get_id() != owner_ || !pending_)
            return false;
        const auto pending = std::exchange(pending_, std::nullopt);
        if (phase != Runtime::RuntimePhase::CommitDeferredLifecycleChanges || now < pending->start || now >= pending->deadline ||
            pending->cancel.IsCancellationRequested())
            return false;
        if (!pending->Matches(expected, output.size()))
            return false;
        if (Capture(source, target, now) != pending->pair)
            return false;
        std::copy_n(pending->values.begin(), pending->count, output.begin());
        return true;
    }

    /** @copydoc NetworkPlayerHandoff::Cancel */
    void NetworkPlayerHandoff::Cancel() noexcept {
        if (std::this_thread::get_id() == owner_) {
            started_ = true;
            pending_.reset();
        }
    }
}  // namespace Horo::Network
