#include "Horo/Network/NetworkTrace.h"

#include "Horo/Foundation/Telemetry/Operation.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <mutex>
#include <utility>

namespace Horo::Network {
    namespace Detail {
        /** @brief One fixed FIFO. Worker completion never waits for the reader or another producer. */
        struct NetworkTraceState final {
            std::mutex mutex;
            std::array<NetworkTraceRecord, NetworkTraceCapacity> records{};
            std::size_t head{};
            std::size_t count{};
            std::atomic<bool> closed{};
            std::atomic<std::uint64_t> dropped{};

            /** @brief Count contention and full-buffer loss independently of the network result. */
            void Drop() noexcept {
                auto value = dropped.load(std::memory_order_relaxed);
                while (value != std::numeric_limits<std::uint64_t>::max() &&
                       !dropped.compare_exchange_weak(value, value + 1, std::memory_order_relaxed)) {
                    // A concurrent producer or drain updated the counter.
                }
            }

            /** @brief Append only to an active owner and never overwrite unread evidence. */
            bool Publish(const NetworkTraceRecord &record) noexcept {
                std::unique_lock lock{mutex, std::try_to_lock};
                if (closed.load())
                    return false;
                if (!lock || count == records.size()) {
                    Drop();
                    return false;
                }
                records[(head + count) % records.size()] = record;
                ++count;
                return true;
            }
        };
    }  // namespace Detail

    /** @copydoc NetworkTrace::NetworkTrace */
    NetworkTrace::NetworkTrace() : state_(std::make_shared<Detail::NetworkTraceState>()) {}

    NetworkTrace::~NetworkTrace() {
        Close();
    }

    /** @copydoc NetworkTrace::Close */
    void NetworkTrace::Close() noexcept {
        std::scoped_lock lock{state_->mutex};
        state_->closed = true;
    }

    /** @copydoc NetworkTrace::Begin */
    NetworkTraceContext NetworkTrace::Begin(ConnectionHandle connection, std::uint64_t tick,
                                            const CancellationToken &cancellation) const noexcept {
        if (!tick || !connection.IsValid() || state_->closed.load() || cancellation.IsCancellationRequested())
            return {};
        NetworkTraceContext context;
        context.state_ = state_;
        context.connection_ = connection;
        context.tick_ = tick;
        context.cancellation_ = cancellation;
        context.correlation_ = Telemetry::AllocateOperationId();
        context.origin_ = std::chrono::steady_clock::now();
        return context;
    }

    /** @copydoc NetworkTrace::Drain */
    NetworkTraceDrain NetworkTrace::Drain(std::span<NetworkTraceRecord> output) noexcept {
        std::scoped_lock lock{state_->mutex};
        const auto count = std::min(state_->count, output.size());
        for (std::size_t i = 0; i < count; ++i)
            output[i] = state_->records[(state_->head + i) % NetworkTraceCapacity];
        state_->head = (state_->head + count) % NetworkTraceCapacity;
        state_->count -= count;
        return {count, state_->dropped.exchange(0)};
    }

    /** @copydoc NetworkTraceContext::Active */
    bool NetworkTraceContext::Active() const noexcept {
        if (!correlation_ || cancellation_.IsCancellationRequested())
            return false;
        const auto state = state_.lock();
        return state && !state->closed.load();
    }

    /** @copydoc NetworkTraceScope::NetworkTraceScope */
    NetworkTraceScope::NetworkTraceScope(const NetworkTraceContext &context, NetworkTraceStage stage) noexcept {
        if (stage >= NetworkTraceStage::Count || !context.Active())
            return;
        child_ = context;
        parent_ = context.parent_;
        child_.parent_ = Telemetry::AllocateOperationId();
        stage_ = stage;
        start_ = std::chrono::steady_clock::now();
    }

    NetworkTraceScope::~NetworkTraceScope() {
        (void)Finish(Telemetry::SpanStatus::Cancelled);
    }

    /** @copydoc NetworkTraceScope::Finish */
    bool NetworkTraceScope::Finish(Telemetry::SpanStatus status) noexcept {
        using namespace std::chrono;
        if (!child_.parent_ || status == Telemetry::SpanStatus::Unset || status > Telemetry::SpanStatus::TimedOut)
            return false;
        const auto context = std::exchange(child_, {});
        const auto state = context.state_.lock();
        if (!state)
            return false;
        if (context.cancellation_.IsCancellationRequested())
            status = Telemetry::SpanStatus::Cancelled;
        return state->Publish({context.connection_, context.tick_, context.correlation_, context.parent_, parent_, stage_, status,
                               duration_cast<nanoseconds>(start_ - context.origin_),
                               duration_cast<nanoseconds>(steady_clock::now() - start_)});
    }
}  // namespace Horo::Network
