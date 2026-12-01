#pragma once

/** @file GameplayBuildContracts.h @brief Owned status values for gameplay build and test clients. */

#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Foundation/OperationId.h"
#include "Horo/Foundation/OperationTypes.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace Horo::Application {
    using GameplayBuildSessionId = std::uint64_t;

    /** @brief Observable lifecycle of one project gameplay build request. */
    enum class GameplayBuildState : std::uint8_t {
        Queued,
        AcquiringLock,
        WaitingForExternalBuild,
        Configuring,
        Building,
        Validating,
        Succeeded,
        Failed,
        Cancelled,
        TimedOut,
    };

    /** @brief Owned thread-safe projection of one build session. */
    struct GameplayBuildSnapshot {
        GameplayBuildSessionId id{};
        std::chrono::steady_clock::time_point startedAt{};
        GameplayBuildState state{GameplayBuildState::Queued};
        std::string phase;
        std::optional<float> progress;
        std::string activeInputHash;
        std::string desiredInputHash;
        std::optional<std::string> pendingInputHash;
        std::uint64_t coalescedRequestCount{};
        bool newerInputsPending{false};
        bool cancellationRequested{false};
        std::string externalLockOwner;
        std::optional<std::chrono::steady_clock::time_point> timeoutDeadline;
        std::optional<OperationId> operationId;
        std::optional<Error> error;
    };

    /** @brief Latest native status of the test operation. */
    struct GameplayTestSnapshot final {
        OperationId operation{};
        OperationState state{OperationState::Queued};
        bool cancellationRequested{};
        std::optional<Error> error;
    };
}  // namespace Horo::Application
