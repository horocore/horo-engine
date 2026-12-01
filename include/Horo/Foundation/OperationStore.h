#pragma once

/**
 * @file OperationStore.h
 * @brief Bounded thread-safe authority for user-facing asynchronous operations.
 */

#include "Horo/Foundation/OperationSnapshot.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

namespace Horo {
    /** @brief Inputs retained when a user-facing operation begins. */
    struct OperationDescriptor {
        OperationKind kind{OperationKind::Other};
        std::string title;
        std::string phase;
        std::string message;
        std::optional<float> progress;
        bool cancellable{false};
        std::function<void()> requestCancel;
    };

    /** @brief Partial operation state replacement applied atomically. */
    struct OperationUpdate {
        OperationState state{OperationState::Running};
        std::string phase;
        std::string message;
        std::optional<float> progress;
        std::optional<Error> error;
    };

    /** @brief Terminal operation consumer used for persistent diagnostic history. */
    class IOperationHistorySink {
    public:
        virtual ~IOperationHistorySink() = default;

        /** @brief Accepts one immutable terminal operation outside the store lock. */
        virtual void AppendTerminal(const OperationRecord &record) = 0;
    };

    /** @brief Persists terminal operation summaries through the process asynchronous logger. */
    class LoggingOperationHistorySink final : public IOperationHistorySink {
    public:
        /** @copydoc IOperationHistorySink::AppendTerminal */
        void AppendTerminal(const OperationRecord &record) override;
    };

    /** @brief Bounded active/recent operation authority with race-safe cancellation. */
    class OperationStore final : public IOperationQuery, public IOperationControl {
    public:
        /**
         * @brief Creates a store with independent active and terminal retention limits.
         * @param activeCapacity Maximum simultaneously active operations.
         * @param recentCapacity Maximum in-memory terminal operations.
         * @param historySink Optional process-owned persistent terminal history sink.
         */
        OperationStore(std::size_t activeCapacity, std::size_t recentCapacity,
                       std::shared_ptr<IOperationHistorySink> historySink = nullptr);

        /** @brief Begins an operation, or returns no ID when active admission is full. */
        [[nodiscard]] std::optional<OperationId> Begin(OperationDescriptor descriptor);

        /** @brief Applies a valid lifecycle/progress update to an active operation. */
        [[nodiscard]] bool Update(OperationId id, OperationUpdate update);

        /** @copydoc IOperationControl::RequestCancel */
        [[nodiscard]] bool RequestCancel(OperationId id) override;

        /** @copydoc IOperationQuery::SnapshotIfChanged */
        [[nodiscard]] std::optional<OperationStoreSnapshot> SnapshotIfChanged(std::uint64_t knownRevision) const override;

    private:
        struct ActiveOperation {
            OperationRecord record;
            std::function<void()> requestCancel;
            bool cancellationDispatched{false};
        };

        const std::size_t activeCapacity_;
        const std::size_t recentCapacity_;
        mutable std::mutex mutex_;
        std::unordered_map<OperationId, ActiveOperation> active_;
        std::deque<OperationRecord> recent_;
        OperationId nextId_{1};
        std::uint64_t revision_{};
        std::uint64_t droppedTerminalCount_{};
        std::shared_ptr<IOperationHistorySink> historySink_;
    };
}  // namespace Horo
