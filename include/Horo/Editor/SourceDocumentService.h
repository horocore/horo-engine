#pragma once

/** @file SourceDocumentService.h
 * @brief Widget-independent editable source ownership and immutable UTF-8 snapshots.
 */

#include "Horo/Editor/SourceDocumentTypes.h"
#include "Horo/Foundation/CancellationToken.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Horo {
    class DurableFileSystem;
    struct FileEntryIdentity;
}  // namespace Horo

namespace Horo::Editor {
    /** @brief A patch tied to an exact owner publication, including its document incarnation. */
    struct SourceBatchEdit final {
        SourceDocumentSnapshot source;
        SourceTextEdit edit;
    };

    /** @brief Immutable worker observation of exact saved bytes and their native mutation witnesses. */
    class SourceBatchDiskEvidence final {
    public:
        /** @brief Reads and checks the saved bytes of every supplied source without accessing the editor owner.
         * @param root Existing authorized project root. @param sources Exact immutable source leases in batch order.
         * @param files Host filesystem metadata authority. @param cancellation Cooperative observer.
         * @return Detached disk evidence or a typed refusal.
         */
        [[nodiscard]] static Result<SourceBatchDiskEvidence> Capture(const std::filesystem::path &root,
                                                                     std::span<const SourceDocumentSnapshot> sources,
                                                                     const DurableFileSystem &files, CancellationToken cancellation = {});
        /** @brief Rechecks one exact loaded source under the caller's publication lease.
         * @return Canonical single-link source path with the same worker-observed native identity, or a conflict.
         */
        [[nodiscard]] Result<std::filesystem::path> RecheckSingle(const std::filesystem::path &root, const SourceDocumentSnapshot &source,
                                                                  const DurableFileSystem &files,
                                                                  CancellationToken cancellation = {}) const;

    private:
        friend class SourceDocumentService;
        struct Data;
        std::shared_ptr<const Data> data_;
    };

    /** @brief A clean source and its payload reserved by the project mutation owner. */
    struct SourceReviewDeletion final {
        SourceDocumentSnapshot source;
        std::filesystem::path payload;
        const SourceBatchDiskEvidence &disk;
    };

    /** @brief A retired source and the exact native Trash payload observed at deletion. */
    struct SourceReviewTrashRestore final {
        SourceDocumentSnapshot original;
        std::filesystem::path payload;
        const FileEntryIdentity &identity;
    };

    /** @brief One history publication plus originating view metadata.
     * @details Only the matching originating view restores this position. Other views retain and clamp their own
     * selection/scroll against the new text. The service never stores live view state or dispatches to widgets.
     */
    struct SourceHistoryResult final {
        SourceDocumentSnapshot snapshot;
        SourceEditingView view;
    };

    /** @brief Native visibility and durability are distinct outcomes. */
    enum class SourceSaveDisposition : std::uint8_t {
        Durable,
        VisibleDurabilityUnconfirmed
    };

    /** @brief Complete source save receipt; an unconfirmed visible write never claims rollback or a clean base. */
    struct SourceSaveResult final {
        SourceDocumentSnapshot snapshot;
        SourceSaveDisposition disposition{SourceSaveDisposition::Durable};
        std::optional<Error> diagnostic; /**< Preserved filesystem cause for an unconfirmed commit. */
    };

    /** @brief One bounded Save All item; failures remain independently inspectable. */
    struct SourceSaveAllItem final {
        DocumentInstanceId instance;
        Result<SourceSaveResult> result;
    };

    /** @brief Single-owner-thread source sessions; no widget, renderer or ambient activation.
     * @details Open/InspectDisk/Reload are explicit bounded loading operations, never draw-loop work.
     * Edits prepare a complete validated replacement before publishing once. All service calls and moves
     * stay on the creating thread; immutable snapshots alone cross threads. No jobs or persistent locks are owned; saves acquire scoped
     * host filesystem locks. Historical reader leases are caller-owned and must be bounded by the consuming service.
     */
    class SourceDocumentService final {
    public:
        /** @brief Creates a project-contained source owner. @param projectRoot Explicit existing authorized directory.
         * @param limits Finite limits no larger than defaults. @throws std::bad_alloc On owner allocation failure.
         */
        explicit SourceDocumentService(const std::filesystem::path &projectRoot, const SourceDocumentLimits &limits = {});
        ~SourceDocumentService();
        SourceDocumentService(SourceDocumentService &&) noexcept;
        SourceDocumentService &operator=(SourceDocumentService &&) noexcept;
        SourceDocumentService(const SourceDocumentService &) = delete;
        SourceDocumentService &operator=(const SourceDocumentService &) = delete;
        /** @brief Admits an exact Source identity and loads its bounded validated bytes, or focuses an existing session.
         * @param identity Registry-issued Source identity; absolutePath must match its canonical project-relative key.
         * @param absolutePath Canonical project-contained file. @param cancellation Cooperative observer.
         * @return Immutable current snapshot or typed failure, without partial admission.
         */
        [[nodiscard]] Result<SourceDocumentSnapshot> Open(const DocumentIdentity &identity, const std::filesystem::path &absolutePath,
                                                          CancellationToken cancellation = {});

        /** @brief Opens one unsaved source draft at an absent project path without writing any file.
         * @param identity Reserved workspace document identity. @param absolutePath Exact absent source path.
         * @param text Complete validated source content. @param cancellation Cooperative cancellation.
         * @return Dirty initial draft, or failure preserving the current owner and disk.
         */
        [[nodiscard]] Result<SourceDocumentSnapshot> StageNew(const DocumentIdentity &identity, const std::filesystem::path &absolutePath,
                                                              std::string text, CancellationToken cancellation = {});
        /** @brief Queries an owner session without I/O. @param instance Exact session identity.
         * @return Snapshot or typed unknown/closed/thread failure.
         */
        [[nodiscard]] Result<SourceDocumentSnapshot> Snapshot(DocumentInstanceId instance) const;
        /** @brief Applies one complete semantic edit. @param instance Exact session. @param edit Revision-fenced byte patch.
         * @param cancellation Cooperative observer. @return Snapshot or typed failure; failed/no-op edits do not advance revision.
         */
        [[nodiscard]] Result<SourceDocumentSnapshot> Edit(DocumentInstanceId instance, const SourceTextEdit &edit,
                                                          CancellationToken cancellation = {});
        /** @brief Publishes one distinct-document batch on the owner lane after checking live snapshots and disk bases.
         * @param edits Exact source snapshots and patches, borrowed only for this call. @param cancellation Cooperative observer.
         * @return Per-document results or a typed failure. Failure leaves buffers and history intact. No disk writes occur.
         */
        [[nodiscard]] Result<SourceEditBatch> EditBatch(std::span<const SourceBatchEdit> edits, CancellationToken cancellation = {});
        /** @brief Publishes an atomic batch after rechecking the worker's disk evidence through the same authority.
         * @param edits Exact source snapshots and patches. @param evidence Worker-verified disk bases in edit order.
         * @param files Active host filesystem authority. @param cancellation Cooperative observer.
         * @return Receipt or failure with all buffers intact. Revalidation reads metadata only.
         */
        [[nodiscard]] Result<SourceEditBatch> EditBatchWithEvidence(std::span<const SourceBatchEdit> edits,
                                                                    const SourceBatchDiskEvidence &evidence, const DurableFileSystem &files,
                                                                    CancellationToken cancellation = {});
        /** @brief Replays all changed documents in an exact batch receipt backward as one owner-lane operation.
         * @param batch Receipt for the current publications. @param cancellation Cooperative observer.
         * @return Updated snapshots in the order of changed items, or failure preserving all buffers and history.
         */
        [[nodiscard]] Result<std::vector<SourceDocumentSnapshot>> UndoBatch(const SourceEditBatch &batch,
                                                                            CancellationToken cancellation = {});
        /** @brief Queries bounded history without I/O. @param instance Exact admitted session.
         * @return Availability or lifecycle/thread failure. */
        [[nodiscard]] Result<SourceHistoryState> History(DocumentInstanceId instance) const;
        /** @brief Undoes one semantic edit without restoring obsolete save or disk observation metadata.
         * @param instance Exact session. @param expectedRevision Current publication. @param cancellation Cooperative observer.
         * @return New monotonic snapshot and originating view; unavailable/stale/cancelled calls preserve history. */
        [[nodiscard]] Result<SourceHistoryResult> Undo(DocumentInstanceId instance, std::uint64_t expectedRevision,
                                                       CancellationToken cancellation = {});
        /** @brief Redoes one undone edit. New edits discard redo; successful reload discards both directions.
         * @param instance Exact session. @param expectedRevision Current publication. @param cancellation Cooperative observer.
         * @return New snapshot and view, or failure preserving text and history. */
        [[nodiscard]] Result<SourceHistoryResult> Redo(DocumentInstanceId instance, std::uint64_t expectedRevision,
                                                       CancellationToken cancellation = {});
        /** @brief Explicitly checks disk without replacing local text or its base. @param instance Exact session.
         * @param cancellation Cooperative observer. @return Snapshot or typed disk error; error disposition is queryable afterward.
         */
        [[nodiscard]] Result<SourceDocumentSnapshot> InspectDisk(DocumentInstanceId instance, CancellationToken cancellation = {});
        /** @brief Explicitly discards local text and loads a new validated disk base; never implicit watcher mutation.
         * @param instance Exact session. @param expectedRevision Exact current observation/edit revision.
         * @param cancellation Cooperative observer. @return Clean new snapshot or failure preserving prior text/base.
         */
        [[nodiscard]] Result<SourceDocumentSnapshot> Reload(DocumentInstanceId instance, std::uint64_t expectedRevision,
                                                            CancellationToken cancellation = {});
        /** @brief Saves the exact current revision after disk-base conflict checks and tracked durable publication.
         * @param request Revision and optional exact external-byte overwrite approval.
         * @param files Host-composed filesystem; callbacks may not mutate document/routing ownership.
         * @param cancellation Checked before native replacement; a visible commit is never cancelled retroactively.
         * @return Complete receipt or typed precommit failure preserving current text/base and destination.
         */
        [[nodiscard]] Result<SourceSaveResult> Save(const SourceSaveRequest &request, DurableFileSystem &files,
                                                    CancellationToken cancellation = {});
        /** @brief Advances owner-lane source autosave; admits at most one ordinary conflict-checked save per call.
         * @param elapsedSeconds Finite positive host delta; invalid deltas perform no work.
         * @param delaySeconds Zero disables/reset timers; otherwise clamped to 1..300 seconds after the latest revision.
         * @param files Host-composed durable filesystem, used only at a due save transition.
         * @return No due work, or the exact save result. Failures retain dirty text and retry after at least 30 seconds.
         * @details Uses the same revision fence, exact disk-base checks and publication path as explicit Save.
         * No overwrite consent is synthesized. Timers die with each document session. Runs on the owner lane.
         */
        [[nodiscard]] std::optional<Result<SourceSaveResult>> UpdateAutosave(float elapsedSeconds, int delaySeconds,
                                                                             DurableFileSystem &files);
        /** @brief Saves every dirty admitted document in stable admission order, retaining per-document failures.
         * @param files Host-composed filesystem. @param cancellation Remaining items return cancellation after request.
         * @return Bounded result list or admission/allocation failure before any save starts.
         */
        [[nodiscard]] Result<std::vector<SourceSaveAllItem>> SaveAll(DurableFileSystem &files, CancellationToken cancellation = {});
        /** @brief Releases one owner session; detached snapshots remain alive. @param instance Exact session.
         * @return Success or typed failure. Closing dirty sessions requires the host's explicit discard/save decision.
         */
        [[nodiscard]] Result<void> Close(DocumentInstanceId instance);
        /** @brief Closes admission and releases all owner roots without invalidating detached readers.
         * @return Success or wrong-thread failure; repeated shutdown is idempotent.
         */
        [[nodiscard]] Result<void> Shutdown();

    private:
        /** @brief Owned destination and borrowed text for one draft prepared by the registry owner. */
        struct DraftRequest final {
            DocumentIdentity identity;
            std::filesystem::path path;
            std::string_view text;
        };

        /** @brief A prepared rekey with exact source, replacement buffer and worker disk evidence. */
        struct RenameRequest final {
            SourceDocumentSnapshot from;
            DocumentIdentity to;
            std::filesystem::path destination;
            std::string_view text;
            const SourceBatchDiskEvidence &disk;
        };

        /** @brief A clean source and its reserved payload path in project Trash. */
        struct DeleteRequest final {
            SourceDocumentSnapshot from;
            std::filesystem::path payload;
            const SourceBatchDiskEvidence &disk;
        };

        /** @brief Stages and atomically publishes one text-only edit batch. */
        [[nodiscard]] Result<SourceEditBatch> PublishBatch(std::span<const SourceBatchEdit> edits, const SourceBatchDiskEvidence *evidence,
                                                           const DurableFileSystem *files, CancellationToken cancellation);
        /** @brief Prepares all roots and disk checks before publishing edits and drafts together. */
        [[nodiscard]] Result<SourceFileReviewBatch> PublishReviewGroup(std::span<const SourceBatchEdit> edits,
                                                                       const SourceBatchDiskEvidence &evidence, DurableFileSystem &files,
                                                                       CancellationToken cancellation, std::span<const DraftRequest> drafts,
                                                                       std::span<const RenameRequest> renames,
                                                                       std::span<const DeleteRequest> deletions);
        /** @brief Replays edit history and retires unchanged drafts only after validating the complete receipt. */
        [[nodiscard]] Result<std::vector<SourceDocumentSnapshot>> UndoWithDrafts(const SourceEditBatch &batch,
                                                                                 std::span<const SourceDocumentSnapshot> drafts,
                                                                                 CancellationToken cancellation,
                                                                                 std::span<const RenameRequest> reverseRenames = {},
                                                                                 DurableFileSystem *files = nullptr,
                                                                                 std::span<const SourceReviewTrashRestore> restores = {});
        friend class SourceFileOpenService;
        /** @brief Prepares a history replay completely before changing its cursor or publishing. */
        [[nodiscard]] Result<SourceHistoryResult> ReplayHistory(DocumentInstanceId instance, std::uint64_t expectedRevision, bool redo,
                                                                CancellationToken cancellation);
        /** @brief Saves to a host-validated replacement identity without postcommit identity allocation. */
        [[nodiscard]] Result<SourceSaveResult> SaveTo(const SourceSaveRequest &request, DurableFileSystem &files, DocumentIdentity identity,
                                                      std::filesystem::path path, CancellationToken cancellation);

        /** @brief Moves the exact saved source, then publishes its new identity and history without allocation.
         * @param request Current source, reserved destination identity and reviewed text.
         * @param files Native filesystem authority.
         * @param cancellation Cooperative observer. @return Rekeyed snapshot or typed failure.
         * @pre The caller retains project mutation authority for both paths.
         */
        [[nodiscard]] Result<SourceDocumentSnapshot> RenameReviewed(const RenameRequest &request, DurableFileSystem &files,
                                                                    CancellationToken cancellation);
        /** @brief Checks owner-thread lifecycle before accessing service storage. */
        [[nodiscard]] Result<void> CheckAccess() const;
        struct Storage;
        std::unique_ptr<Storage> storage_;
    };
}  // namespace Horo::Editor
