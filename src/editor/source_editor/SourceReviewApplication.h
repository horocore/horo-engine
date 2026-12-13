#pragma once

/** @file SourceReviewApplication.h @brief Deferred, explicitly requested application of a reviewed proposal. */
#include "Horo/Editor/ProposedChangeSet.h"
#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "Horo/Editor/SourceEditBatch.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/Platform.h"
#include "SourceReviewCommand.h"

namespace Horo::Editor {
    class ProjectMutationCoordinator;
    class SourceFileOpenService;
    class WorkspacePanelHost;

    /** @brief Native evidence and project paths retained for a reviewed deletion. */
    struct SourceReviewTrashEntry final {
        SourceDocumentSnapshot source;
        std::filesystem::path original;
        std::filesystem::path payload;
        std::filesystem::path manifest;
        std::optional<FileEntryIdentity> payloadIdentity;
        std::optional<FileEntryIdentity> manifestIdentity;
    };

    /** @brief Owns the exact review decisions and evidence until the workspace safely dispatches the command. */
    struct SourceReviewApplication final {
        Proposals::ReviewDecisions decisions;
        Proposals::ProjectPolicy policy;
        std::shared_ptr<const Proposals::WorkspaceEditPlan> plan;
    };

    /** @brief Lifetime of the currently applied review, owned only by its transaction owner. */
    struct SourceReviewValidationLifetime final {};

    /** @brief Live owner evidence for one exact saved proposal, ready for a separate disk verification.
     * @details The receipt carries no permission to save, build, or run tests.
     */
    struct SavedSourceReview final {
        std::shared_ptr<const Proposals::SourceReviewAudit> audit;
        std::vector<SourceDocumentSnapshot> sources;
        std::vector<SourceDocumentId> removed;
        std::weak_ptr<const SourceReviewValidationLifetime> lifetime;

        /** @brief Checks the saved bytes and removed names without changing the workspace.
         * @param root Authorized canonical project root.
         * @param files Host filesystem authority.
         * @param cancellation Observer for the enclosing validation operation.
         * @return Success for current matching evidence, or a typed stale, disk, or cancellation error.
         * @details Runs on an I/O worker. A successful observation is only valid for that checkpoint.
         */
        [[nodiscard]] Result<void> VerifyDisk(const std::filesystem::path &root, const DurableFileSystem &files,
                                              const CancellationToken &cancellation) const;
    };

    /** @brief Queues an exact source review only within the current workspace and an idle command slot.
     * @param project Current project identity. @param decisions Reviewed proposal and choices.
     * @param policy Current project review policy. @param plan Plan bound to the reviewed proposal.
     * @param lifetime Lifetime of the requesting workspace. @param command Slot for the deferred transaction.
     * @return True when the application request was queued.
     */
    [[nodiscard]] bool QueueSourceReview(std::string_view project, const Proposals::ReviewDecisions &decisions,
                                         const Proposals::ProjectPolicy &policy,
                                         const std::shared_ptr<const Proposals::WorkspaceEditPlan> &plan, const CancellationToken &lifetime,
                                         SourceReviewCommand &command);

    /** @brief Owns the last applied source group and dispatches explicit editor source transaction commands. */
    class SourceReviewTransactions final {
    public:
        /** @brief Consumes Apply or Undo through the source document owner.
         * @param command Deferred owner-lane request. @param documents Live source owner.
         * @param jobs Host job system. @param root Authorized workspace root.
         * @param files Host filesystem authority, retained by the host until its job system drains.
         * @param open Source and registry owner for staged file operations.
         * @param mutations Project mutation authority for restoring a deleted source.
         * @return True for a recognized command.
         */
        bool Process(const SourceReviewCommand &command, SourceDocumentService &documents, const JobSystem *jobs,
                     const std::filesystem::path &root, DurableFileSystem *files, SourceFileOpenService *open = nullptr,
                     const ProjectMutationCoordinator *mutations = nullptr);
        /** @brief Polls one preparing job without waiting.
         * @param documents Current source owner. @param files Host filesystem authority.
         * @param open Source and registry owner for staged file operations.
         * @param host Workspace presentation using the same registry, when present.
         * @param mutations Project mutation authority for explicit file moves.
         * @return True if a source draft or buffer group was published.
         */
        bool Poll(SourceDocumentService &documents, DurableFileSystem *files, SourceFileOpenService *open = nullptr,
                  WorkspacePanelHost *host = nullptr, const ProjectMutationCoordinator *mutations = nullptr);
        /** @brief Polls history jobs and requests the initial read once for this workspace.
         * @param jobs Host job system. @param root Authorized project root.
         * @param mutations Shared project mutation owner. @param files Tracked filesystem.
         * @details Adopted attribution carries no source owner receipt or undo authority.
         */
        void UpdateAuditHistory(const JobSystem *jobs, const std::filesystem::path &root,
                                const ProjectMutationCoordinator *mutations = nullptr, DurableFileSystem *files = nullptr);
        /** @brief Records the just-published receipt after Poll returned true.
         * @param jobs Host job system. @param root Authorized project root.
         * @param mutations Shared project mutation owner. @param files Tracked filesystem.
         * @pre Host owners outlive their jobs. No source bytes cross the history boundary.
         */
        void RecordAppliedAudit(const JobSystem *jobs, const std::filesystem::path &root, const ProjectMutationCoordinator *mutations,
                                DurableFileSystem *files);
        /** @brief Drains an application write and its final observed outcome during orderly workspace retirement.
         * @param jobs Host job system. @param root Authorized project root.
         * @param mutations Shared project mutation owner. @param files Tracked filesystem.
         * @return True only if the queued history writes completed durably within the shutdown wait.
         */
        [[nodiscard]] bool DrainAuditHistory(const JobSystem *jobs, const std::filesystem::path &root,
                                             const ProjectMutationCoordinator *mutations, DurableFileSystem *files);
        /** @brief Reads the latest feedback and whether every changed document still permits group undo. */
        [[nodiscard]] Proposals::SourceTransactionStatus Status() const noexcept;
        /** @brief Identifies an unchanged live buffer published by the latest applied review.
         * @param source Current source publication from the workspace document owner.
         * @return True for a changed edit, draft, or rename whose exact application receipt remains current.
         */
        [[nodiscard]] bool IsAppliedSource(const SourceDocumentSnapshot &source) const noexcept;
        /** @brief Captures the current durable editor revision of every changed or moved source in the latest review.
         * @param documents Current workspace source owner.
         * @return Evidence for an exact saved application, or a typed stale result. A reopened historical audit has no authority.
         */
        [[nodiscard]] Result<SavedSourceReview> CaptureSavedReview(const SourceDocumentService &documents) const;
        /** @brief Stages one grouped undo when its receipt remains current.
         * @param lifetime Lifetime of the requesting workspace. @param command Slot for the deferred transaction.
         * @return True when undo was queued. An unsuccessful request leaves the command untouched.
         */
        [[nodiscard]] bool QueueUndo(const CancellationToken &lifetime, SourceReviewCommand &command) const;

    private:
        /** @brief Replaces the live application and withdraws validation of its predecessor. */
        void PublishAudit(std::shared_ptr<const Proposals::SourceReviewAudit> audit) noexcept;
        /** @brief Records a completed undo and withdraws validation of the reverted application. */
        void MarkUndone() noexcept;
        /** @brief Classifies the latest successful group's owner or save evidence. */
        [[nodiscard]] Proposals::SourceReviewDisposition Disposition() const noexcept;
        /** @brief Schedules the initial read only when no earlier read was submitted or attempted. */
        void BeginHistoryRead(const JobSystem *jobs, const std::filesystem::path &root);
        /** @brief Consumes one completed write without waiting on an I/O worker. */
        void PollHistoryWrite();

        /** @brief Submits immutable review preparation on the host job system. */
        void Start(std::shared_ptr<const SourceReviewApplication> request, const JobSystem *jobs, const std::filesystem::path &root,
                   const DurableFileSystem *files, const CancellationToken &lifetime);
        /** @brief Replays the current source review as one group. */
        void Undo(const SourceEditBatch &receipt, SourceDocumentService &documents, const CancellationToken &lifetime);
        /** @brief Directs an exact unchanged draft undo through the owning document registry. */
        void UndoDraft(const SourceDocumentSnapshot &receipt, SourceFileOpenService *open, const DurableFileSystem *files,
                       const CancellationToken &lifetime);
        /** @brief Reverts the exact edit and draft receipt together. */
        void UndoDraftGroup(const std::shared_ptr<const SourceFileReviewBatch> &receipt, SourceFileOpenService *open,
                            const DurableFileSystem *files, const CancellationToken &lifetime);
        /** @brief Captures current disk evidence for every reverse rename on the I/O worker. */
        void StartGroupRestore(const std::shared_ptr<const SourceFileReviewBatch> &receipt, const JobSystem *jobs,
                               const std::filesystem::path &root, const DurableFileSystem *files, const CancellationToken &lifetime);
        /** @brief Restores the current review's owned Trash payload without overwriting an existing file. */
        void UndoDelete(const SourceDocumentSnapshot &receipt, SourceFileOpenService *open, DurableFileSystem *files,
                        const ProjectMutationCoordinator *mutations, const CancellationToken &lifetime);
        /** @brief Observes the exact current renamed file before restoring its original name and buffer. */
        void StartRenameRestore(const SourceDocumentSnapshot &receipt, const JobSystem *jobs, const std::filesystem::path &root,
                                const DurableFileSystem *files, const CancellationToken &lifetime);
        /** @brief Stages and presents one draft or retires the draft if the workspace rejects its tab. */
        bool CommitDraft(Proposals::PreparedSourceCreate &creation, SourceFileOpenService *open, WorkspacePanelHost *host,
                         const DurableFileSystem &files, const CancellationToken &lifetime);
        /** @brief Moves an explicitly confirmed clean source to project Trash before closing its tab. */
        bool CommitDelete(Proposals::PreparedSourceDelete &deletion, SourceFileOpenService *open, DurableFileSystem &files,
                          const ProjectMutationCoordinator *mutations, const CancellationToken &lifetime);
        /** @brief Applies the confirmed rename through the source owner and its routing registry. */
        bool CommitRename(Proposals::PreparedSourceRename &rename, SourceFileOpenService *open, DurableFileSystem &files,
                          const ProjectMutationCoordinator *mutations, const CancellationToken &lifetime);

        struct RenameRestore final {
            SourceDocumentSnapshot current;
            SourceDocumentSnapshot original;
            SourceBatchDiskEvidence disk;
        };

        /** @brief The exact applied group bound to new disk evidence for its reverse moves. */
        struct GroupRestore final {
            std::shared_ptr<const SourceFileReviewBatch> receipt;
            std::vector<SourceBatchDiskEvidence> disk;
        };

        /** @brief Reverses a confirmed rename after its live document and disk evidence are rechecked. */
        bool CommitRenameRestore(const RenameRestore &restore, SourceFileOpenService *open, DurableFileSystem &files,
                                 const ProjectMutationCoordinator *mutations, const CancellationToken &lifetime);
        /** @brief Restores the group's names, buffers and draft state under one project mutation lease. */
        bool CommitGroupRestore(const GroupRestore &restore, SourceFileOpenService *open, DurableFileSystem &files,
                                const ProjectMutationCoordinator *mutations, const CancellationToken &lifetime);
        SourceEditBatch batch_;
        SourceDocumentSnapshot draft_;
        std::shared_ptr<const SourceFileReviewBatch> fileGroup_;
        std::vector<SourceReviewTrashEntry> fileGroupTrash_;
        SourceDocumentSnapshot renamed_;
        SourceDocumentSnapshot beforeRename_;

        using DeletedSource = SourceReviewTrashEntry;

        /** @brief Restores a witnessed payload, or returns the resulting conflict or recovery disposition. */
        static Proposals::SourceTransactionFeedback RestoreDeletedFile(DeletedSource &deleted, SourceFileOpenService &open,
                                                                       DurableFileSystem &files,
                                                                       const ProjectMutationCoordinator &mutations,
                                                                       const CancellationToken &lifetime);
        std::optional<DeletedSource> deleted_;
        std::shared_ptr<const Proposals::SourceReviewAudit> audit_;
        mutable std::shared_ptr<const SourceReviewValidationLifetime> validationLifetime_;
        Proposals::SourceTransactionFeedback feedback_{};
        bool reverted_{};
        std::optional<Proposals::SourceReviewDisposition> committedFileOutcome_;

        using Candidate = std::variant<Proposals::PreparedSourceReview, RenameRestore, GroupRestore>;

        struct Preparation final {
            JobHandle job;
            CancellationToken lifetime;
            std::shared_ptr<std::optional<Candidate>> output;
            Proposals::SourceTransactionFeedback failure{Proposals::SourceTransactionFeedback::ApplyFailed};
        };

        std::optional<Preparation> preparing_;

        struct HistoryRead final {
            JobHandle job;
            std::shared_ptr<std::shared_ptr<const Proposals::SourceReviewAudit>> latest;
        };

        struct HistoryWrite final {
            JobHandle job;
            std::shared_ptr<std::uint64_t> sequence;
        };

        std::optional<HistoryRead> auditRead_;
        std::optional<HistoryWrite> auditWrite_;
        std::uint64_t auditSequence_{};
        Proposals::SourceReviewDisposition scheduledDisposition_{};
        bool auditReadRequested_{};
        bool auditWriteRequested_{}; /**< Current live audit has entered persistence, even if the first append failed. */
        bool auditHistoryError_{};
    };
}  // namespace Horo::Editor
