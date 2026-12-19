#pragma once

/**
 * @file NetworkTrace.h
 * @brief Bounded, opt-in timing evidence for network jobs. No packet or ambient log fields.
 */
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/Telemetry/Telemetry.h"
#include "Horo/Network/NetworkHandles.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace Horo::Network {
    /** @brief Fixed number of completed stages retained between owner drains. */
    inline constexpr std::size_t NetworkTraceCapacity = 256;

    /** @brief Closed vocabulary for local profiler aggregation. */
    enum class NetworkTraceStage : std::uint8_t {
        OwnerDispatch,
        Session,
        Capture,
        Encode,
        Schedule,
        Decode,
        Apply,
        Replay,
        Gameplay,
        Count
    };

    /** @brief One terminal measurement relative to the initial I/O or host admission. */
    struct NetworkTraceRecord final {
        ConnectionHandle connection;
        std::uint64_t tick{};
        std::uint64_t correlation{};
        std::uint64_t operation{};
        std::uint64_t parent{};
        NetworkTraceStage stage{};
        Telemetry::SpanStatus status{};
        std::chrono::nanoseconds offset{};
        std::chrono::nanoseconds duration{};
    };

    /** @brief Counts since the preceding drain, including losses on contention or overflow. */
    struct NetworkTraceDrain final {
        std::size_t copied{};
        std::uint64_t dropped{};
    };

    namespace Detail {
        struct NetworkTraceState;
    }

    /** @brief Copyable job context. An empty value disables instrumentation without clock or allocator access. */
    class NetworkTraceContext final {
    public:
        /** @brief Test whether the source is still accepting work. @return False after shutdown or cancellation. */
        [[nodiscard]] bool Active() const noexcept;

    private:
        friend class NetworkTrace;
        friend class NetworkTraceScope;
        std::weak_ptr<Detail::NetworkTraceState> state_;
        CancellationToken cancellation_;
        ConnectionHandle connection_;
        std::uint64_t tick_{};
        std::uint64_t correlation_{};
        std::uint64_t parent_{};
        std::chrono::steady_clock::time_point origin_{};
    };

    /** @brief One trace owner per service or session. Allocate only when tracing is enabled. */
    class NetworkTrace final {
    public:
        /** @brief Preallocate fixed storage. May throw std::bad_alloc during setup. */
        NetworkTrace();
        ~NetworkTrace();
        NetworkTrace(const NetworkTrace &) = delete;
        NetworkTrace &operator=(const NetworkTrace &) = delete;

        /** @brief Start one logical operation, with no inherited log context.
         * @param connection Exact local connection including generation.
         * @param tick Positive network tick at admission.
         * @param cancellation Optional job lifetime shared by descendant scopes.
         * @return Empty context for cancelled, closed or invalid admissions.
         */
        [[nodiscard]] NetworkTraceContext Begin(ConnectionHandle connection, std::uint64_t tick,
                                                const CancellationToken &cancellation = {}) const noexcept;
        /** @brief Copy completed spans in completion order. Unread records remain queued.
         * @param output Owner-provided storage.
         * @return Copied count and saturating losses since the last drain.
         */
        [[nodiscard]] NetworkTraceDrain Drain(std::span<NetworkTraceRecord> output) noexcept;
        /** @brief Fence future writes and retain completed evidence for a final drain. Idempotent. */
        void Close() noexcept;

    private:
        std::shared_ptr<Detail::NetworkTraceState> state_;
    };

    /** @brief Stack scope for one stage. Pass Context() to queued jobs instead of retaining the scope. */
    class NetworkTraceScope final {
    public:
        /** @brief Measure a synchronous Result-returning operation without storing the callable or its arguments.
         * @param context Timing lineage, or an empty context for direct execution without clock reads.
         * @param stage Approved category.
         * @param operation Synchronous operation. Exceptions propagate and cancel the scope.
         * @return Original typed result with an independent, best-effort terminal measurement.
         */
        template <typename Operation>
        [[nodiscard]] static auto Measure(const NetworkTraceContext &context, NetworkTraceStage stage, Operation &&operation) {
            if (!context.Active())
                return operation();
            NetworkTraceScope scope{context, stage};
            auto result = operation();
            (void)scope.Finish(result.HasValue() ? Telemetry::SpanStatus::Succeeded : Telemetry::SpanStatus::Failed);
            return result;
        }

        /** @brief Start a timed stage if the owner and job are live.
         * @param context Root or parent scope context.
         * @param stage Approved stage category.
         */
        NetworkTraceScope(const NetworkTraceContext &context, NetworkTraceStage stage) noexcept;
        ~NetworkTraceScope();
        NetworkTraceScope(const NetworkTraceScope &) = delete;
        NetworkTraceScope &operator=(const NetworkTraceScope &) = delete;

        /** @brief Capture numeric lineage and lifetime fences. @return Child context or disabled value. */
        [[nodiscard]] NetworkTraceContext Context() const noexcept {
            return child_;
        }

        /** @brief Publish at most once without waiting for space. Unfinished scopes cancel on destruction.
         * @param status Terminal outcome. Concurrent job cancellation overrides this value.
         * @return True only if a terminal record entered the bounded queue.
         */
        [[nodiscard]] bool Finish(Telemetry::SpanStatus status) noexcept;

    private:
        NetworkTraceContext child_;
        NetworkTraceStage stage_{};
        std::uint64_t parent_{};
        std::chrono::steady_clock::time_point start_{};
    };
}  // namespace Horo::Network
