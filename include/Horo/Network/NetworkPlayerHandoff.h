#pragma once

/**
 * @file NetworkPlayerHandoff.h
 * @brief Optional one-shot transfer of explicitly declared player scalars between committed authority worlds.
 */
#include "Horo/Network/NetworkGameSession.h"
#include "Horo/Network/ReplicationSerializer.h"

#include <array>
#include <span>
#include <variant>

namespace Horo::Network {
    /** @brief Borrowed only for one call. Supply a current lease for this game's committed world. */
    struct NetworkPlayerHandoffEndpoint final {
        NetworkGameSession &game;
        NetworkGamePlayer player;
        const ReplicationWorldReadLease &world;
    };

    /** @brief Detached scalar state. No object references, assets, strings or opaque buffers. */
    using NetworkPlayerHandoffValue = std::variant<bool, std::int64_t, std::uint64_t>;

    /** @brief One host-declared player field. Only Boolean, SignedInteger and UnsignedInteger are supported. */
    struct NetworkPlayerHandoffField final {
        FieldId id;
        ReplicationValueKind kind{ReplicationValueKind::Count};
        bool operator==(const NetworkPlayerHandoffField &) const noexcept = default;
    };

    /** @brief Independently supplied on each side. Field IDs must be strictly increasing. */
    struct NetworkPlayerHandoffDescriptor final {
        ReplicationSchemaId schema;
        ReplicationSchemaVersion version;
        std::span<const NetworkPlayerHandoffField> fields;
    };

    /** @brief Owner-thread capability for a single overlapping player. Does not own games or keep worlds alive. */
    class NetworkPlayerHandoff final {
    public:
        /** @brief Fixed maximum number of copied fields per player. */
        static constexpr std::size_t MaximumFields = 16;
        /** @brief Bind to the current host thread. */
        NetworkPlayerHandoff() = default;
        NetworkPlayerHandoff(const NetworkPlayerHandoff &) = delete;
        NetworkPlayerHandoff &operator=(const NetworkPlayerHandoff &) = delete;

        /** @brief Stage an owned copy once. A failed owner attempt also closes this capability.
         * @param source Confirmed player in the outgoing game.
         * @param target Same authenticated peer confirmed in the new game.
         * @param descriptor Explicit host-selected scalar allowlist.
         * @param values Authoritative values in descriptor order.
         * @param now Current positive admission tick.
         * @param deadline Exclusive end of the host overlap window.
         * @param cancel Host transition cancellation.
         * @return True only if a bounded snapshot is pending.
         */
        [[nodiscard]] bool Prepare(NetworkPlayerHandoffEndpoint source, NetworkPlayerHandoffEndpoint target,
                                   NetworkPlayerHandoffDescriptor descriptor, std::span<const NetworkPlayerHandoffValue> values,
                                   std::uint64_t now, std::uint64_t deadline, CancellationToken cancel = {});

        /** @brief Consume the pending snapshot on the first owner attempt, including rejection.
         * @param source Revalidated outgoing binding.
         * @param target Revalidated incoming binding.
         * @param expected Target's exact schema, version and ordered field declarations.
         * @param output Exact-sized detached destination, unchanged on failure.
         * @param now Current admission tick before the deadline.
         * @param phase Current host phase, required to be CommitDeferredLifecycleChanges.
         * @return True if the caller can apply all values at this safe point.
         */
        [[nodiscard]] bool Take(NetworkPlayerHandoffEndpoint source, NetworkPlayerHandoffEndpoint target,
                                NetworkPlayerHandoffDescriptor expected, std::span<NetworkPlayerHandoffValue> output, std::uint64_t now,
                                Runtime::RuntimePhase phase);
        /** @brief Close this capability on the owner thread without publishing values. */
        void Cancel() noexcept;

    private:
        struct Pin final {
            NetworkGamePlayer player;
            CancellationToken jobs;
            std::uint64_t mapping;
            bool operator==(const Pin &) const noexcept = default;
        };

        struct Pair final {
            Pin source;
            Pin target;
            bool operator==(const Pair &) const noexcept = default;
        };

        struct Pending final {
            Pair pair;
            std::uint64_t start;
            std::uint64_t deadline;
            CancellationToken cancel;
            ReplicationSchemaId schema;
            ReplicationSchemaVersion version;
            std::size_t count;
            std::array<NetworkPlayerHandoffField, MaximumFields> fields{};
            std::array<NetworkPlayerHandoffValue, MaximumFields> values{};

            /** @brief Match the complete receiving schema and output extent before copying any field. */
            [[nodiscard]] bool Matches(NetworkPlayerHandoffDescriptor expected, std::size_t extent) const noexcept;
        };

        /** @brief Revalidate both committed games against their current leases and player admissions. */
        static std::optional<Pair> Capture(NetworkPlayerHandoffEndpoint source, NetworkPlayerHandoffEndpoint target, std::uint64_t now);

        const std::thread::id owner_{std::this_thread::get_id()};
        bool started_{};
        std::optional<Pending> pending_;
    };
}  // namespace Horo::Network
