#pragma once

/** @file OperationSnapshot.h @brief Owned operation snapshots and presentation capabilities. */

#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Foundation/OperationId.h"
#include "Horo/Foundation/OperationTypes.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Horo {
    /** @brief Immutable operation state copied to presentation clients. */
    struct OperationRecord {
        OperationId id{};
        OperationKind kind{OperationKind::Other};
        OperationState state{OperationState::Queued};
        std::string title;
        std::string phase;
        std::string message;
        std::optional<float> progress;
        std::optional<Error> error;
        std::chrono::steady_clock::time_point startedAt;
        std::optional<std::chrono::steady_clock::time_point> finishedAt;
        bool cancellable{false};
    };

    /** @brief Owned bounded projection returned to slow presentation consumers. */
    struct OperationStoreSnapshot {
        std::uint64_t revision{};
        std::size_t activeCapacity{};
        std::size_t recentCapacity{};
        std::uint64_t droppedTerminalCount{};
        std::vector<OperationRecord> operations;
    };

    /** @brief Read-only operation capability exposed to presentation surfaces. */
    class IOperationQuery {
    public:
        virtual ~IOperationQuery() = default;

        /** @brief Returns a new owned snapshot only when the store revision changed.
         * @param knownRevision Revision the consumer already holds.
         * @return The current snapshot or no value when its revision matches.
         */
        [[nodiscard]] virtual std::optional<OperationStoreSnapshot> SnapshotIfChanged(std::uint64_t knownRevision) const = 0;
    };

    /** @brief Narrow operation-control capability exposed to presentation surfaces. */
    class IOperationControl {
    public:
        virtual ~IOperationControl() = default;

        /** @brief Requests cooperative cancellation without waiting for completion.
         * @param id Identity of the operation to cancel.
         * @return Whether the request was accepted.
         */
        [[nodiscard]] virtual bool RequestCancel(OperationId id) = 0;
    };
}  // namespace Horo
