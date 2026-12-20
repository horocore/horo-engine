#pragma once

/** @file PageReadGroup.h
 * @brief Owner-lane demand for one generation-scoped virtual texture page decode.
 */

#include "Horo/VirtualTexture/PageProvider.h"

#include <span>

namespace Horo::VirtualTexture {
    /** @brief Exact host fence for sharing one physical read. All identities are nonzero and never reused within their scope. */
    struct PageReadScope final {
        PageReadRequest request; /**< One owner-issued operation shared by all consumers. */
        std::uint64_t descriptorGeneration{};
        std::uint64_t deviceGeneration{}; /**< Opaque host realization epoch, independent of provider identity. */
        std::uint64_t reservation{};      /**< Unique within the host's reservation generation. */
        std::uint64_t reservationGeneration{};
        bool operator==(const PageReadScope &) const = default;
    };

    /** @brief One nonzero consumer identity and its independent stop signal for the duration of a read. */
    struct PageConsumer final {
        std::uint64_t id{};
        CancellationToken cancellation;
        bool operator==(const PageConsumer &) const noexcept = default;
    };

    /** @brief Detached evidence of one accepted CPU decode. It pins neither the provider nor page bytes. */
    class DecodedPageSnapshot final {
    public:
        /** @brief Returns the original request and all host generations by value. */
        [[nodiscard]] PageReadScope Scope() const noexcept {
            return scope_;
        }

        /** @brief Returns the exact decoded byte charge at delivery. */
        [[nodiscard]] std::size_t DecodedBytes() const noexcept {
            return decodedBytes_;
        }

        /** @brief Returns the number of admitted recipients at delivery, independent of later cancellation. */
        [[nodiscard]] std::size_t ConsumerCount() const noexcept {
            return consumerCount_;
        }

    private:
        friend class DecodedPageDemand;

        DecodedPageSnapshot(const PageReadScope &scope, std::size_t decodedBytes, std::size_t consumerCount) noexcept
            : scope_(scope), decodedBytes_(decodedBytes), consumerCount_(consumerCount) {}

        PageReadScope scope_;
        std::size_t decodedBytes_;
        std::size_t consumerCount_;
    };

    /** @brief Move-only owner of one decoded buffer and its original consumer registrations. */
    class DecodedPageDemand final {
    public:
        DecodedPageDemand(const DecodedPageDemand &) = delete;
        DecodedPageDemand &operator=(const DecodedPageDemand &) = delete;
        DecodedPageDemand(DecodedPageDemand &&) noexcept = default;
        DecodedPageDemand &operator=(DecodedPageDemand &&) noexcept = default;

        /** @brief Returns a detached CPU delivery record. This grants no residency or access authority. */
        [[nodiscard]] DecodedPageSnapshot Snapshot() const noexcept {
            return {scope_, page_.bytes.size(), consumers_.size()};
        }

        /**
         * @brief Identifies a recipient without disclosing its cancellation token.
         * @param index Zero-based index in admission order at delivery.
         * @return Registered ID or empty outside the delivered set.
         */
        [[nodiscard]] std::optional<std::uint64_t> ConsumerId(std::size_t index) const noexcept;

        /**
         * @brief Rechecks the original scope and recipient at the owner's deferred use point.
         * @param active Current provider selected by the owner.
         * @param current Fresh host scope including descriptor, device and reservation generations.
         * @param consumer Original ID and cancellation token.
         * @return Read-only bytes for immediate use or a typed stale or cancellation failure.
         * @pre Serialize use with replacement. Discard the span before moving or destroying this owner or leaving the safe point.
         */
        [[nodiscard]] Result<std::span<const std::byte>> Borrow(const PageProvider &active, const PageReadScope &current,
                                                                const PageConsumer &consumer) const &;
        Result<std::span<const std::byte>> Borrow(const PageProvider &, const PageReadScope &, const PageConsumer &) const && = delete;

    private:
        friend class PageReadGroup;

        DecodedPageDemand(const PageReadScope &scope, PageReadResult &&page, std::vector<PageConsumer> &&consumers) noexcept
            : scope_(scope), page_(std::move(page)), consumers_(std::move(consumers)) {}

        PageReadScope scope_;
        PageReadResult page_;
        std::vector<PageConsumer> consumers_;
    };

    /** @brief Owner-observed CPU lifecycle. Reading includes queued work until the owner consumes its outcome. */
    enum class PageReadPhase {
        Reading,
        Decoded,
        Stale,
        Cancelled,
        Failed
    };

    /** @brief Detached evidence for one operation. It retains neither page storage nor cancellation tokens. */
    struct PageReadSnapshot final {
        const PageReadScope scope;             /**< Original operation and host generations. */
        const PageReadPhase phase;             /**< Decoded records delivery only and grants no residency or access authority. */
        const std::uint64_t revision;          /**< Starts at one and advances on each new registration and once at termination. */
        const std::size_t registeredConsumers; /**< All distinct admitted IDs, including cancelled recipients. */
        bool operator==(const PageReadSnapshot &) const = default;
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

        /** @brief Capture the CPU retirement signal before terminal polling or shutdown. Delivered demand remains host-owned. */
        [[nodiscard]] std::optional<PageReadRetirement> Retirement() const noexcept {
            return job_ ? job_->Retirement() : std::nullopt;
        }

        /** @brief Captures owner state without polling the scheduler. Terminal evidence survives repeated shutdown. */
        [[nodiscard]] PageReadSnapshot Snapshot() const noexcept {
            return {scope_, phase_, registeredConsumers_ + static_cast<std::uint64_t>(phase_ != PageReadPhase::Reading),
                    registeredConsumers_};
        }

        /** @brief Cancels all demand without joining a worker. Destruction alone abandons the underlying job. */
        void Shutdown();

    private:
        explicit PageReadGroup(PageReadScope scope, std::size_t maximumConsumers);
        /** @brief Closes an admitted read once and preserves its first terminal outcome. */
        void Finish(PageReadPhase phase);
        PageReadPhase phase_{PageReadPhase::Reading};
        std::size_t registeredConsumers_{1};
        PageReadScope scope_;
        std::size_t maximumConsumers_{};
        std::vector<PageConsumer> consumers_;
        std::optional<PageReadJob> job_;
    };
}  // namespace Horo::VirtualTexture
