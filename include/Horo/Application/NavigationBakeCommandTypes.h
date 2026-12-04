#pragma once

/** @file NavigationBakeCommandTypes.h @brief Commands and read-only status for project Navigation baking. */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Foundation/OperationId.h"
#include "Horo/Foundation/OperationTypes.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Navigation/NavigationBakeScopeId.h"
#include "Horo/Navigation/NavigationBakeTypes.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Application {
    struct NavigationBakePublication;

    /** @brief Owned invocation fence retained by source capture through final adoption. */
    struct NavigationBakeInvocation final {
        CancellationToken cancellation;
        std::chrono::steady_clock::time_point deadline{std::chrono::steady_clock::time_point::max()};
        std::function<bool()> authorityStopped; /**< Thread-safe owned revocation view; no borrowed protocol callbacks. */
    };

    /** @brief One complete project operation; selection never filters the captured replacement closure. */
    struct NavigationBakeCommandRequest final {
        Navigation::NavigationBakeExecutionMode execution{Navigation::NavigationBakeExecutionMode::BuildAndPublish};
        std::optional<std::vector<Navigation::NavigationBakeSurfaceKey>> surfaces;
        NavigationBakeInvocation invocation;
    };

    /** @brief Immutable bounded operation projection. Publication is present only for this successful build. */
    struct NavigationBakeCommandSnapshot final {
        std::uint64_t id{};
        std::uint64_t revision{};
        OperationState state{OperationState::Queued};
        std::string phase;
        std::optional<float> progress;
        std::optional<Error> diagnostic;
        Navigation::NavigationBakeExecutionMode execution{Navigation::NavigationBakeExecutionMode::BuildAndPublish};
        std::optional<OperationId> bakeOperation;
        std::optional<Sha256Digest> inputFingerprint;
        std::size_t surfaceCount{};
        std::size_t tileCount{};
        std::shared_ptr<const NavigationBakePublication> publication;

        /** @brief Reports whether capture and bake have both stopped. @return True for a terminal operation. */
        [[nodiscard]] bool IsTerminal() const noexcept {
            using enum OperationState;
            return state == Succeeded || state == Failed || state == Cancelled;
        }
    };
}  // namespace Horo::Application
