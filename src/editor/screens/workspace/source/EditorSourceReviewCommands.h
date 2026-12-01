#pragma once

/** @file EditorSourceReviewCommands.h @brief Routes workspace view requests to the source review transaction owner. */

#include <filesystem>
#include <memory>
#include <string_view>

namespace Horo {
    class CancellationToken;
    class DurableFileSystem;
    class JobSystem;
}  // namespace Horo

namespace Horo::Editor {
    struct EditorWorkspaceViewCommandData;
    class ProjectMutationCoordinator;
    class SourceDocumentService;
    class SourceFileOpenService;
    class SourceReviewTransactions;

    namespace Proposals {
        class ProjectPolicy;
        class ReviewDecisions;
        struct WorkspaceEditPlan;
    }  // namespace Proposals

    /** @brief Queues Apply for an idle workspace view command.
     * @param project Current project identity. @param decisions Reviewed proposal and choices.
     * @param policy Current project review policy. @param plan Plan bound to the reviewed proposal.
     * @param lifetime Lifetime of the requesting workspace. @param command Workspace view command slot.
     * @return True when the application request was queued.
     */
    [[nodiscard]] bool QueueSourceReviewApplication(std::string_view project, const Proposals::ReviewDecisions &decisions,
                                                    const Proposals::ProjectPolicy &policy,
                                                    const std::shared_ptr<const Proposals::WorkspaceEditPlan> &plan,
                                                    const CancellationToken &lifetime, EditorWorkspaceViewCommandData &command);

    /** @brief Queues the current source review Undo for an idle workspace view command.
     * @param transactions Source review owner. @param lifetime Lifetime of the requesting workspace.
     * @param command Workspace view command slot. @return True when undo was queued.
     */
    [[nodiscard]] bool QueueSourceReviewUndo(const SourceReviewTransactions &transactions, const CancellationToken &lifetime,
                                             EditorWorkspaceViewCommandData &command);

    /** @brief Dispatches a deferred workspace view Apply or Undo to the source review owner.
     * @param transactions Source review owner. @param command Deferred workspace view command.
     * @param documents Current source owner. @param jobs Host job system. @param root Authorized workspace root.
     * @param files Host filesystem authority. @param open Source and registry owner for staged file operations.
     * @param mutations Project mutation authority for restoring a deleted source.
     * @return True when the view request was handled by the source review transaction owner.
     */
    bool ProcessSourceReviewCommand(SourceReviewTransactions &transactions, const EditorWorkspaceViewCommandData &command,
                                    SourceDocumentService &documents, const JobSystem *jobs, const std::filesystem::path &root,
                                    DurableFileSystem *files, SourceFileOpenService *open = nullptr,
                                    const ProjectMutationCoordinator *mutations = nullptr);
}  // namespace Horo::Editor
