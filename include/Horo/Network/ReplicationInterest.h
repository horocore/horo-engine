#pragma once

/**
 * @file ReplicationInterest.h
 * @brief Owner-thread collection of routing candidates from pinned, read-only world projections.
 */

#include "Horo/Network/NetworkProjectSettings.h"
#include "Horo/Network/ReplicationRoles.h"

#include <array>
#include <span>
#include <stop_token>

namespace Horo::Network {
    /** @brief Exact committed world cut and recipient. Travel and profile replacement advance generation. */
    struct InterestQuery final {
        NetworkSessionGeneration session;
        ReplicationAuthorityEpoch authority;
        NetworkPeerId recipient;
        std::uint64_t generation{};
        std::uint64_t tick{};
        constexpr auto operator<=>(const InterestQuery &) const noexcept = default;
    };

    /** @brief Only Complete publishes candidates. Saturation requires deferral or an explicit recovery policy. */
    enum class InterestStatus : std::uint8_t {
        Complete,
        Invalid,
        Stale,
        Cancelled,
        Revoked,
        Failed,
        ProviderLimit,
        WorkLimit,
        CandidateLimit
    };

    /** @brief Per-provider charge before deduplication, including work spent on a rejected query. */
    struct InterestCost final {
        std::uint32_t provider{};
        std::uint32_t visits{};
        std::uint32_t candidates{};
    };

    /** @brief Call-scoped writer. One charged visit permits at most one candidate. A rejected operation poisons the entire cut. */
    class InterestWriter final {
    public:
        InterestWriter(const InterestWriter &) = delete;
        InterestWriter &operator=(const InterestWriter &) = delete;

        /** @brief Debit one bounded projection step before examining a record. @return False when collection must stop. */
        [[nodiscard]] bool Visit() noexcept;

        /** @brief Contribute a routing fact from the most recent visit. @param object Exact occurrence. @return False on rejection. */
        [[nodiscard]] bool Emit(NetworkObjectId object) noexcept;

    private:
        friend class InterestProviders;

        InterestWriter(ReplicationAuthorityEpoch authority, std::stop_token cancel, std::span<NetworkObjectId> storage,
                       std::uint32_t visits) noexcept
            : authority_(authority), cancel_(cancel), storage_(storage), remaining_(visits) {}

        /** @brief Check cancellation before debiting work or accepting a candidate. @return True while the writer remains live. */
        [[nodiscard]] bool Active() noexcept;

        ReplicationAuthorityEpoch authority_;
        std::stop_token cancel_;
        std::stop_token revoked_;
        std::span<NetworkObjectId> storage_;
        std::uint32_t remaining_{};
        std::size_t count_{};
        InterestCost *cost_{};
        InterestStatus status_{InterestStatus::Complete};
        bool visited_{};
    };

    /** @brief Immutable provider pinned for one query. No Scene mutation, blocking, retention or uncharged scans. */
    class IInterestProjection {
    public:
        virtual ~IInterestProjection() = default;
        /**
         * @brief Examine indexed projection facts synchronously, stopping on writer rejection.
         * @param query Exact admitted world cut and peer.
         * @param writer Borrowed visit and candidate budget.
         * @return True only after complete traversal of the requested projection.
         */
        [[nodiscard]] virtual bool Collect(const InterestQuery &query, InterestWriter &writer) const noexcept = 0;
    };

    /** @brief Objects borrow caller scratch until reuse. Costs borrow the registry until the next query. */
    struct InterestResult final {
        InterestStatus status{};
        std::span<const NetworkObjectId> objects;
        std::span<const InterestCost> costs;
        InterestQuery cut{}; /**< Exact successful collection identity, invalid on failure. */
    };

    /** @brief Stack-scoped registration and collection for a pinned cut, used by the authority scheduler. */
    class InterestProviders final {
    public:
        static constexpr std::size_t Capacity = 16;

        InterestProviders() = default;
        InterestProviders(const InterestProviders &) = delete;
        InterestProviders &operator=(const InterestProviders &) = delete;
        InterestStatus Register(std::uint32_t, InterestQuery, const IInterestProjection &&, std::stop_token = {}) = delete;

        /**
         * @brief Register once by stable non-zero ID. Registration is sealed on first query.
         * @param id Provider identity for canonical ordering and diagnostics.
         * @param cut Exact projection identity. All providers must match the first accepted cut.
         * @param projection Borrowed immutable snapshot, alive through all calls.
         * @param revoked Lifetime cancellation, independent of the current query.
         * @return Complete on admission, otherwise a typed rejection.
         */
        [[nodiscard]] InterestStatus Register(std::uint32_t id, InterestQuery cut, const IInterestProjection &projection,
                                              std::stop_token revoked = {}) noexcept;

        /**
         * @brief Collect the complete sorted union. No authority is granted by candidate membership.
         * @param cut Exact current connection and snapshot.
         * @param visits Scheduler reservation in examined records for this connection.
         * @param candidates Profile limit on emitted candidates, including duplicates.
         * @param scratch Caller-provided workspace, never read it except through the successful result.
         * @param cancel Owner cancellation for this collection.
         * @return Empty object span on any failure, plus attributable attempted costs.
         */
        [[nodiscard]] InterestResult Query(InterestQuery cut, NetworkCountLimit visits, NetworkCountLimit candidates,
                                           std::span<NetworkObjectId> scratch, std::stop_token cancel = {}) noexcept;

    private:
        struct Entry {
            std::uint32_t id{};
            InterestQuery cut{};
            const IInterestProjection *projection{};
            std::stop_token revoked;
        };

        /** @brief Check cancellation and all registered lifetimes, including providers already visited. */
        [[nodiscard]] InterestStatus Interruption(const std::stop_token &cancel) const noexcept;
        std::array<Entry, Capacity> entries_{};
        std::array<InterestCost, Capacity> costs_{};
        std::size_t size_{};
        bool sealed_{};
        bool collecting_{};
    };
}  // namespace Horo::Network
