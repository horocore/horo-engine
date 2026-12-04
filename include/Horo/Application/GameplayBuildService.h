#pragma once

/**
 * @file GameplayBuildService.h
 * @brief Asynchronous cache-aware native gameplay module build capability.
 */

#include "Horo/Application/GameplayBuildContracts.h"
#include "Horo/Application/GameplayBuildRequest.h"
#include "Horo/Foundation/BuildOutputStore.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/OperationId.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>

namespace Horo {
    class DurableFileSystem;
    class IExternalProcessRunner;
    class OperationStore;
}  // namespace Horo

namespace Horo::Application {
    /** @brief Project-scoped asynchronous native gameplay build authority. */
    class GameplayBuildService final {
    public:
        struct State;

        /**
         * @brief Creates a service borrowing process, worker, filesystem and optional observation authorities.
         */
        GameplayBuildService(IExternalProcessRunner &processes, JobSystem &jobs, DurableFileSystem &files,
                             BuildOutputStore *output = nullptr, OperationStore *operations = nullptr);
        ~GameplayBuildService();
        GameplayBuildService(const GameplayBuildService &) = delete;
        GameplayBuildService &operator=(const GameplayBuildService &) = delete;

        /** @brief Starts, joins, or coalesces a project build. */
        [[nodiscard]] Result<GameplayBuildSessionId> Start(GameplayBuildRequest request) const;
        /** @brief Starts a build whose cancellation belongs to one explicit caller.
         * @param request Same trusted inputs used by the editor's ordinary build.
         * @param stop Synchronous admission check after preparing inputs and before publishing the operation.
         * @return An isolated session, or a typed refusal if the project already has a live build.
         * @details Ordinary builds cannot coalesce into this session. Native output and operation stores still observe it.
         */
        [[nodiscard]] Result<GameplayBuildSessionId> StartIsolated(GameplayBuildRequest request, const std::function<bool()> &stop) const;
        /** @brief Returns the latest session snapshot. */
        [[nodiscard]] std::optional<GameplayBuildSnapshot> Query(GameplayBuildSessionId id) const;
        /**
         * @brief Returns the active session for one project, if any.
         * @param projectRoot Project root used when starting the build.
         * @return An owned snapshot; terminal sessions are excluded.
         */
        [[nodiscard]] std::optional<GameplayBuildSnapshot> QueryActiveProject(const std::filesystem::path &projectRoot) const;
        /** @brief Finds the latest terminal build's output operation for exactly one project.
         * @param projectRoot Project root used when starting the build.
         * @return Exact operation identity if the terminal build published correlated output.
         * @details The output store still owns retention and can reject an evicted operation.
         */
        [[nodiscard]] std::optional<OperationId> QueryLatestCompletedOutput(const std::filesystem::path &projectRoot) const;
        /** @brief Requests cooperative cancellation for an active session. */
        [[nodiscard]] bool RequestCancel(GameplayBuildSessionId id) const;
        /** @brief Reports whether the last validated build matches current project inputs. */
        [[nodiscard]] bool IsUpToDate(const GameplayBuildRequest &request) const;
        /** @brief Cancels and joins all service-owned work. */
        void Shutdown() const noexcept;

    private:
        /** @brief Shares project admission, publication, and job submission for both start policies. */
        [[nodiscard]] Result<GameplayBuildSessionId> StartImpl(GameplayBuildRequest request, bool isolated,
                                                               const std::function<bool()> &stop) const;
        std::shared_ptr<State> state_;
    };
}  // namespace Horo::Application
