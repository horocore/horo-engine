#include "EditorSourceReviewCommands.h"

#include "../EditorWorkspaceViewCommandData.h"
#include "editor/source_editor/SourceReviewApplication.h"

namespace Horo::Editor {
    /** @copydoc QueueSourceReviewApplication */
    bool QueueSourceReviewApplication(const std::string_view project, const Proposals::ReviewDecisions &decisions,
                                      const Proposals::ProjectPolicy &policy,
                                      const std::shared_ptr<const Proposals::WorkspaceEditPlan> &plan, const CancellationToken &lifetime,
                                      EditorWorkspaceViewCommandData &command) {
        if (command.command != EditorWorkspaceViewCommand::None ||
            !QueueSourceReview(project, decisions, policy, plan, lifetime, command.sourceReviewCommand))
            return false;
        command.command = EditorWorkspaceViewCommand::ApplySourceReview;
        return true;
    }

    /** @copydoc QueueSourceReviewUndo */
    bool QueueSourceReviewUndo(const SourceReviewTransactions &transactions, const CancellationToken &lifetime,
                               EditorWorkspaceViewCommandData &command) {
        if (command.command != EditorWorkspaceViewCommand::None || !transactions.QueueUndo(lifetime, command.sourceReviewCommand))
            return false;
        command.command = EditorWorkspaceViewCommand::UndoSourceReview;
        return true;
    }

    /** @copydoc ProcessSourceReviewCommand */
    bool ProcessSourceReviewCommand(SourceReviewTransactions &transactions, const EditorWorkspaceViewCommandData &command,
                                    SourceDocumentService &documents, const JobSystem *jobs, const std::filesystem::path &root,
                                    DurableFileSystem *files, SourceFileOpenService *open, const ProjectMutationCoordinator *mutations) {
        const auto &review = command.sourceReviewCommand;
        const bool apply = command.command == EditorWorkspaceViewCommand::ApplySourceReview &&
                           std::holds_alternative<std::shared_ptr<const SourceReviewApplication>>(review.request);
        const bool undo = command.command == EditorWorkspaceViewCommand::UndoSourceReview &&
                          std::holds_alternative<std::shared_ptr<const SourceReviewUndoRequest>>(review.request);
        return (apply || undo) && transactions.Process(review, documents, jobs, root, files, open, mutations);
    }
}  // namespace Horo::Editor
