#pragma once

/** @file WorkspaceAiAuthoringCommand.h @brief Owning workspace AI authoring command value. */

#include <memory>

namespace Horo::Editor {
    struct WorkspaceAiAuthoringRequests;

    /** @brief Carries detached authoring requests through the workspace command with independent copies. */
    class WorkspaceAiAuthoringCommand final {
    public:
        /** @brief Creates an allocation-free empty authoring command. */
        WorkspaceAiAuthoringCommand() noexcept;
        /** @brief Takes the detached requests emitted by an explicit authoring action.
         * @param requests Owned typed intent values.
         */
        WorkspaceAiAuthoringCommand(WorkspaceAiAuthoringRequests &&requests);
        ~WorkspaceAiAuthoringCommand();
        WorkspaceAiAuthoringCommand(const WorkspaceAiAuthoringCommand &);
        WorkspaceAiAuthoringCommand &operator=(const WorkspaceAiAuthoringCommand &);
        WorkspaceAiAuthoringCommand(WorkspaceAiAuthoringCommand &&) noexcept;
        WorkspaceAiAuthoringCommand &operator=(WorkspaceAiAuthoringCommand &&) noexcept;

        /** @brief Borrows the owned requests when the command carries an authoring action. */
        [[nodiscard]] const WorkspaceAiAuthoringRequests *Values() const noexcept {
            return values_.get();
        }

        /** @brief Borrows the owned requests for draft assembly and test fixtures. */
        [[nodiscard]] WorkspaceAiAuthoringRequests *Values() noexcept {
            return values_.get();
        }

        /** @brief Creates the request group when an authoring producer amends a frame command.
         * @return Requests owned by this command until its replacement or destruction.
         */
        [[nodiscard]] WorkspaceAiAuthoringRequests &Edit();

    private:
        std::unique_ptr<WorkspaceAiAuthoringRequests> values_;
    };
}  // namespace Horo::Editor
