#pragma once

/** @file PageReadGroup.h
 * @brief Owner-lane demand for one generation-scoped virtual texture page decode.
 */

#include "Horo/VirtualTexture/PageProvider.h"

namespace Horo::VirtualTexture {
    /** @brief Exact host fence for sharing one physical read. All identities are nonzero and never reused within their scope. */
    struct PageReadScope final {
        PageReadRequest request; /**< One owner-issued operation shared by all consumers. */
        std::uint64_t descriptorGeneration{};
        std::uint64_t deviceGeneration{}; /**< Opaque host realization epoch, independent of provider identity. */
        std::uint64_t reservation{}; /**< Unique within the host's reservation generation. */
        std::uint64_t reservationGeneration{};
        bool operator==(const PageReadScope &) const = default;
    };

    /** @brief One nonzero consumer identity and its independent stop signal for the duration of a read. */
    struct PageConsumer final {
        std::uint64_t id{};
        CancellationToken cancellation;
        bool operator==(const PageConsumer &) const noexcept = default;
    };

    /** @brief Sole owner delivery. The host charges the detached bytes once and rechecks tokens before later use. */
    struct DecodedPageDemand final {
        PageReadResult page;
        std::vector<PageConsumer> consumers; /**< Live consumers in admission order at the delivery safe point. */
    };

    /** @brief One bounded CPU read. The host serializes every call with provider replacement and owns scheduler shutdown. */
    class PageReadGroup final {
    public:
        PageReadGroup(const PageReadGroup &) = delete;
        PageReadGroup &operator=(const PageReadGroup &) = delete;

        /**
         * @brief Reserves all consumer storage before scheduling a single background decode.
         * @param provider Active CPU provider.
         * @param jobs Host-owned bounded job system.
         * @param scope Exact pending owner operation and reservation.
         * @param first Initial consumer. Its cancellation never becomes the job's parent token.
         * @param maximumConsumers Host-admitted distinct consumer limit for this operation, including cancelled IDs.
         * @return Exclusive group or a typed rejection without an outstanding read.
         */
        [[nodiscard]] static Result<std::unique_ptr<PageReadGroup>> Begin(const PageProvider &provider, const JobSystem &jobs,
                                                                          PageReadScope scope, PageConsumer first,
                                                                          std::size_t maximumConsumers);

        /**
         * @brief Joins compatible demand without queueing work. Repeating an identical registration is idempotent.
         * @param active Current provider.
         * @param requested Exact group fence of the joining consumer.
         * @param consumer Nonzero identity and stop signal. Identities cannot be rebound.
         * @return Success or typed stale, cancelled, closed or capacity failure.
         */
        [[nodiscard]] Result<void> Join(const PageProvider &active, const PageReadScope &requested, PageConsumer consumer);

        /**
         * @brief At the owner safe point, drops cancelled demand and consumes the completed read exactly once.
         * @param active Current provider.
         * @param current Current owner operation, descriptor, device and reservation evidence.
         * @return Empty while pending. A terminal result closes admission and never implies renderer residency.
         */
        [[nodiscard]] Result<std::optional<DecodedPageDemand>> Poll(const PageProvider &active, const PageReadScope &current);

        /** @brief Cancels all demand without joining a worker. Destruction alone abandons the underlying job. */
        void Shutdown();

    private:
        explicit PageReadGroup(PageReadScope scope, std::size_t maximumConsumers);
        PageReadScope scope_;
        std::size_t maximumConsumers_{};
        std::vector<PageConsumer> consumers_;
        std::optional<PageReadJob> job_;
    };
}  // namespace Horo::VirtualTexture
