#include "SourceReviewApplication.h"

#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Editor/SourceDocumentErrors.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Foundation/Platform.h"
#include "SourceReviewHistory.h"

#include <algorithm>
#include <chrono>
#include <new>
#include <utility>

namespace Horo::Editor {
    /** @brief Immutable receipts captured when the workspace requested undo. */
    struct SourceReviewUndoRequest final {
        SourceEditBatch edits;
        SourceDocumentSnapshot draft;
        std::shared_ptr<const SourceFileReviewBatch> fileGroup;
        SourceDocumentSnapshot rename;
        SourceDocumentSnapshot deletion;
    };

    namespace {
        using Feedback = Proposals::SourceTransactionFeedback;

        /** @brief Separates irreversible native visibility from the directory durability result. */
        struct FileMove final {
            bool visible{};
            bool durable{};
            Feedback refusal{};
        };

        /** @brief Keeps a platform move refusal distinct from a stale document or occupied name. */
        Feedback MoveRefusal(const Error &error) {
            const auto code = error.code.Value();
            if (code == DurableFileErrors::CrossVolume.code.Value())
                return Feedback::CrossVolume;
            if (code == DurableFileErrors::MoveUnsupported.code.Value())
                return Feedback::MoveUnsupported;
            return Feedback::None;
        }

        /** @brief Calls the protected no-replace move without dropping the receipt on provider exceptions. */
        FileMove MoveObserved(DurableFileSystem &files, const std::filesystem::path &source, const std::filesystem::path &target) {
            AtomicFileReplacementReceipt receipt;
            try {
                const auto moved = files.MoveFileNoReplaceTracked(source, target, receipt);
                return {receipt.WasCommitted(), receipt.WasCommitted() && moved.HasValue(),
                        moved.HasError() && !receipt.WasCommitted() ? MoveRefusal(moved.ErrorValue()) : Feedback::None};
            } catch (...) {
                return {receipt.WasCommitted(), false};
            }
        }

        /** @brief Removes only a failed attempt's empty directory and owned metadata. */
        void RetireEmptyTrash(DurableFileSystem &files, const std::filesystem::path &manifest, const std::filesystem::path &directory,
                              const bool ownsManifest) noexcept {
            try {
                if (ownsManifest)
                    static_cast<void>(files.RemoveDurable(manifest));
                static_cast<void>(files.RemoveDurable(directory));
            } catch (...) {
                // Unpublished metadata may remain for inspection. No source payload is removed here.
            }
        }

        /** @brief Creates the exact local Trash directory after verifying physical project containment. */
        Result<std::filesystem::path> PrepareTrash(const std::filesystem::path &root, DurableFileSystem &files) {
            using Output = Result<std::filesystem::path>;
            const auto trash = root / ".horo/local/trash";
            std::error_code error;
            if (std::filesystem::weakly_canonical(trash, error) != trash || error)
                return Output::Failure(MakeError(SourceDocumentErrors::SaveConflict));
            const auto parents = files.CreateDirectoryPath(trash, DirectoryCreationMode::Parents);
            if (parents.HasError())
                return Output::Failure(parents.ErrorValue());
            const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
            auto attempt = trash / ("source-review-" + std::to_string(tick));
            const auto created = files.CreateDirectoryPath(attempt, DirectoryCreationMode::Single);
            if (created.HasError() || !created.Value())
                return Output::Failure(MakeError(SourceDocumentErrors::SaveConflict));
            if (std::filesystem::weakly_canonical(attempt, error) != attempt || error)
                return Output::Failure(MakeError(SourceDocumentErrors::SaveConflict));
            return Output::Success(std::move(attempt));
        }

        /** @brief Records the original relative path before the source can leave its original name. */
        bool WriteTrashManifest(DurableFileSystem &files, const std::filesystem::path &path, const SourceDocumentId &source,
                                bool &created) {
            const auto description = std::string{"horo.source-review-trash.v1\n"} + source.Value() + "\n";
            return files.WritePrivateDurable(path, std::as_bytes(std::span{description}), created).HasValue() &&
                   files.SyncDirectory(path.parent_path()).HasValue() && files.SyncDirectory(path.parent_path().parent_path()).HasValue();
        }

        /** @brief Captures a Trash file's no-follow witness only at its exact physical path. */
        std::optional<FileEntryIdentity> TrashFileIdentity(const DurableFileSystem &files, const std::filesystem::path &path) noexcept {
            try {
                std::error_code error;
                if (std::filesystem::weakly_canonical(path, error) != path || error)
                    return std::nullopt;
                const auto observed = files.InspectEntry(path);
                if (observed.HasError() || !observed.Value())
                    return std::nullopt;
                const auto &entry = *observed.Value();
                return entry.kind == FileEntryKind::RegularFile && entry.hardLinks == 1 ? entry.identity : std::nullopt;
            } catch (...) {
                return std::nullopt;
            }
        }

        /** @brief Distinguishes lost source or workspace evidence from an invalid operation. */
        Feedback FailureFeedback(const Error &error, const Feedback fallback) {
            namespace Source = SourceDocumentErrors;
            if (const auto refusal = MoveRefusal(error); refusal != Feedback::None)
                return refusal;
            const auto code = error.code.Value();
            if (code == Source::Cancelled.code.Value())
                return Feedback::Cancelled;
            if (code == Proposals::Errors::StaleBase.code.Value() || code == Proposals::Errors::PolicyDenied.code.Value() ||
                code == Source::Stale.code.Value() || code == Source::SaveConflict.code.Value() ||
                code == Source::DiskChanged.code.Value() || code == Source::Removed.code.Value() || code == Source::Closed.code.Value() ||
                code == Source::ReadFailed.code.Value())
                return Feedback::Conflict;
            return fallback;
        }

        /** @brief Moves a reviewed file while holding project mutation authority. */
        Result<SourceDocumentSnapshot> MoveReviewSource(SourceFileOpenService &open, const ProjectMutationCoordinator &mutations,
                                                        const SourceDocumentSnapshot &from, const SourceDocumentId &to, std::string text,
                                                        const SourceBatchDiskEvidence &disk, DurableFileSystem &files,
                                                        const CancellationToken &lifetime) {
            const auto lease = mutations.TryAcquire({open.ProjectRoot(), ProjectMutationOwner::Asset, "source-review-rename"});
            if (lease.HasError())
                return Result<SourceDocumentSnapshot>::Failure(lease.ErrorValue());
            return open.RenameReviewed(from, to, std::move(text), disk, files, lifetime);
        }

        /** @brief Surfaces uncertainty after either direction of a reviewed rename. */
        Feedback RenameFailure(const Error &error, const Feedback fallback) {
            return error.code.Value() == SourceDocumentErrors::SaveOutcomeUnknown.code.Value() ? Feedback::RenameRecovery
                                                                                               : FailureFeedback(error, fallback);
        }

        /** @brief Owns unpublished Trash attempts and leaves any visible payload available for recovery. */
        class ReviewTrash final {
        public:
            explicit ReviewTrash(DurableFileSystem &files) : files_(files) {}

            ~ReviewTrash() noexcept {
                if (preserve_)
                    return;
                for (const auto &attempt : attempts_) {
                    try {
                        std::error_code error;
                        if (attempt.directory.empty() || std::filesystem::canonical(attempt.directory, error) != attempt.directory || error)
                            continue;
                        const auto payload = files_.InspectEntry(attempt.directory / "payload");
                        if (payload.HasValue() && !payload.Value())
                            RetireEmptyTrash(files_, attempt.manifest, attempt.directory,
                                             attempt.witness && TrashFileIdentity(files_, attempt.manifest) == attempt.witness);
                    } catch (...) {
                        // A failed cleanup leaves the reserved directory available for inspection.
                    }
                }
            }

            /** @brief Reserves and records one source's original name before any move begins. */
            Result<std::filesystem::path> Reserve(const std::filesystem::path &root, const SourceDocumentId &source) {
                using Output = Result<std::filesystem::path>;
                auto &attempt = attempts_.emplace_back();
                auto directory = PrepareTrash(root, files_);
                if (directory.HasError())
                    return directory;
                attempt.directory = std::move(directory).Value();
                attempt.manifest = attempt.directory / "source-review-manifest";
                bool created{};
                const bool written = WriteTrashManifest(files_, attempt.manifest, source, created);
                if (created)
                    attempt.witness = TrashFileIdentity(files_, attempt.manifest);
                if (!written || !attempt.witness)
                    return Output::Failure(MakeError(SourceDocumentErrors::ReadFailed));
                return Output::Success(attempt.directory / "payload");
            }

            /** @brief Retains all manifests for a successful group or uncertain rollback. */
            void Preserve() noexcept {
                preserve_ = true;
            }

        private:
            struct Attempt final {
                std::filesystem::path directory;
                std::filesystem::path manifest;
                std::optional<FileEntryIdentity> witness;
            };

            DurableFileSystem &files_;
            std::vector<Attempt> attempts_;
            bool preserve_{};
        };

        /** @brief Prepares one owned Trash payload per accepted deletion while holding project authority. */
        Result<Proposals::SourceReviewApplied> ApplyWithTrash(const Proposals::PreparedSourceReview &review, SourceFileOpenService &open,
                                                              DurableFileSystem &files, const CancellationToken &lifetime,
                                                              std::vector<SourceReviewTrashEntry> &entries) {
            using Output = Result<Proposals::SourceReviewApplied>;
            try {
                ReviewTrash trash{files};
                std::vector<SourceReviewDeletion> deletions;
                deletions.reserve(review.FileOperations().size());
                entries.reserve(review.FileOperations().size());
                for (const auto &operation : review.FileOperations()) {
                    const auto *deletion = std::get_if<Proposals::PreparedSourceDelete>(&operation);
                    if (!deletion)
                        continue;
                    if (lifetime.IsCancellationRequested())
                        return Output::Failure(MakeError(SourceDocumentErrors::Cancelled));
                    auto payload = trash.Reserve(open.ProjectRoot(), deletion->source.Identity().key.source);
                    if (payload.HasError())
                        return Output::Failure(std::move(payload).ErrorValue());
                    auto target = std::move(payload).Value();
                    auto manifest = target.parent_path() / "source-review-manifest";
                    const auto witness = TrashFileIdentity(files, manifest);
                    entries.push_back({deletion->source, {}, target, std::move(manifest), {}, witness});
                    deletions.push_back({deletion->source, std::move(target), deletion->disk});
                }
                auto applied = review.CommitFileGroup(open, files, lifetime, deletions);
                if (applied.HasValue() || applied.ErrorValue().code.Value() == SourceDocumentErrors::SaveOutcomeUnknown.code.Value())
                    trash.Preserve();
                if (applied.HasValue()) {
                    for (auto &entry : entries)
                        entry.payloadIdentity = TrashFileIdentity(files, entry.payload);
                }
                return applied;
            } catch (const std::bad_alloc &) {
                return Output::Failure(MakeError(Proposals::Errors::Bounds));
            }
        }

        /** @brief Holds project authority for physical moves in the accepted group. */
        Result<Proposals::SourceReviewApplied> CommitReviewedFileGroup(const Proposals::PreparedSourceReview &review,
                                                                       SourceFileOpenService &open, DurableFileSystem &files,
                                                                       const ProjectMutationCoordinator *mutations,
                                                                       const CancellationToken &lifetime,
                                                                       std::vector<SourceReviewTrashEntry> &entries) {
            const bool physical = std::ranges::any_of(review.FileOperations(), [](const auto &operation) {
                return !std::holds_alternative<Proposals::PreparedSourceCreate>(operation);
            });
            if (!physical)
                return review.CommitFileGroup(open, files, lifetime);
            using Output = Result<Proposals::SourceReviewApplied>;
            if (!mutations)
                return Output::Failure(MakeError(Proposals::Errors::Invalid));
            const auto lease = mutations->TryAcquire({open.ProjectRoot(), ProjectMutationOwner::Asset, "source-review-group"});
            if (lease.HasError())
                return Output::Failure(lease.ErrorValue());
            return ApplyWithTrash(review, open, files, lifetime, entries);
        }

        /** @brief Requires witness authority for every Trash payload retained by the exact group. */
        bool TrashReceiptsCurrent(const SourceFileReviewBatch &receipt, const std::span<const SourceReviewTrashEntry> entries) noexcept {
            return receipt.deletions == entries.size() && std::ranges::all_of(entries, [](const auto &entry) {
                return entry.payloadIdentity.has_value();
            });
        }

        /** @brief Detects a competing file or portable alias before discarding a draft, even before the next watcher update. */
        Feedback CheckDraftDestinations(const std::span<const SourceDocumentSnapshot> drafts, const SourceFileOpenService &open,
                                        const DurableFileSystem *files, const CancellationToken &lifetime) {
            for (const auto &draft : drafts) {
                if (!files)
                    return Feedback::UndoFailed;
                const auto state = Proposals::ObserveSourceDestination(draft.Identity().key.source, open.ProjectRoot(), *files, lifetime);
                if (lifetime.IsCancellationRequested())
                    return Feedback::Cancelled;
                if (state != Proposals::SourcePathState::Absent)
                    return Feedback::Conflict;
            }
            return Feedback::None;
        }

        /** @brief Checks that every effective edit and opened draft still belongs to the latest group. */
        bool CanUndoFileGroup(const SourceFileReviewBatch &receipt) noexcept {
            const auto edits = receipt.edits.Items();
            return (receipt.edits.CanUndo() || !std::ranges::any_of(edits, &SourceBatchItem::changed)) &&
                   std::ranges::all_of(edits,
                                       [](const auto &item) {
                return !item.changed || item.snapshot.IsCurrent();
            }) && std::ranges::all_of(receipt.drafts, &SourceDocumentSnapshot::IsCurrent) &&
                   std::ranges::all_of(receipt.renames, &SourceDocumentSnapshot::IsCurrent);
        }

        /** @brief Reports durable save only when every changed buffer and draft was saved. */
        Proposals::SourceReviewDisposition FileGroupDisposition(const SourceFileReviewBatch &receipt) noexcept {
            using enum Proposals::SourceReviewDisposition;
            bool pending{};
            const auto observe = [&](const SourceDocumentSnapshot &snapshot) {
                if (snapshot.WasSavedInPlace())
                    return true;
                pending = true;
                return snapshot.IsCurrent();
            };
            const auto renameCurrent = [&](const SourceDocumentSnapshot &snapshot) {
                return snapshot.Dirty() ? observe(snapshot) : snapshot.IsCurrent();
            };
            if (!std::ranges::all_of(receipt.drafts, observe) || !std::ranges::all_of(receipt.renames, renameCurrent) ||
                !std::ranges::all_of(receipt.edits.Items(), [&](const auto &item) {
                return !item.changed || observe(item.snapshot);
            }))
                return Stale;
            return pending ? Applied : Saved;
        }

        /** @brief Admits only the clean applied root or its immediate confirmed in-place save publication. */
        bool CaptureSavedSource(const SourceDocumentService &documents, const SourceDocumentSnapshot &applied,
                                std::vector<SourceDocumentSnapshot> &sources) {
            auto current = documents.Snapshot(applied.Identity().instance);
            if (current.HasError() || current.Value().Dirty() || current.Value().ExternalState() != SourceExternalState::InSync)
                return false;
            const auto &source = current.Value();
            // An in-place save retains the reviewed text object. Document and revision numbers can repeat across workspaces.
            if (!source.SharesStateWith(applied) &&
                (!applied.IsCurrentInPlaceSave() || source.Revision() - 1 != applied.Revision() ||
                 source.BaseRevision() != source.Revision() || source.TextLease() != applied.TextLease()))
                return false;
            sources.push_back(std::move(current).Value());
            return true;
        }

        /** @brief Captures structural changes from one successful grouped application. */
        bool CaptureSavedFileGroup(const SourceDocumentService &documents, const SourceFileReviewBatch &group,
                                   std::span<const SourceReviewTrashEntry> trash, SavedSourceReview &receipt) {
            if (!TrashReceiptsCurrent(group, trash) || group.renames.size() != group.renamedFrom.size())
                return false;
            const auto capture = [&](const SourceDocumentSnapshot &source) {
                return CaptureSavedSource(documents, source, receipt.sources);
            };
            if (!std::ranges::all_of(group.drafts, capture) || !std::ranges::all_of(group.renames, capture))
                return false;
            for (const auto &original : group.renamedFrom)
                receipt.removed.push_back(original.Identity().key.source);
            for (const auto &entry : trash)
                receipt.removed.push_back(entry.source.Identity().key.source);
            return true;
        }
    }  // namespace

    /** @copydoc SavedSourceReview::VerifyDisk */
    Result<void> SavedSourceReview::VerifyDisk(const std::filesystem::path &root, const DurableFileSystem &files,
                                               const CancellationToken &cancellation) const {
        const auto cancelled = [] {
            return Result<void>::Failure(MakeError(SourceDocumentErrors::Cancelled));
        };
        if (cancellation.IsCancellationRequested())
            return cancelled();
        if (!audit || (sources.empty() && removed.empty()))
            return Result<void>::Failure(MakeError(Proposals::Errors::Invalid));
        if (lifetime.expired())
            return Result<void>::Failure(MakeError(Proposals::Errors::StaleBase));
        if (!sources.empty()) {
            const auto observed = SourceBatchDiskEvidence::Capture(root, sources, files, cancellation);
            if (observed.HasError())
                return Result<void>::Failure(observed.ErrorValue());
        }
        for (const auto &path : removed) {
            const auto state = Proposals::ObserveSourceDestination(path, root, files, cancellation);
            if (cancellation.IsCancellationRequested())
                return cancelled();
            if (state != Proposals::SourcePathState::Absent)
                return Result<void>::Failure(MakeError(Proposals::Errors::StaleBase));
        }
        if (cancellation.IsCancellationRequested())
            return cancelled();
        if (lifetime.expired() || !std::ranges::all_of(sources, &SourceDocumentSnapshot::IsCurrent))
            return Result<void>::Failure(MakeError(Proposals::Errors::StaleBase));
        return Result<void>::Success();
    }

    /** @copydoc QueueSourceReview */
    bool QueueSourceReview(const std::string_view project, const Proposals::ReviewDecisions &decisions,
                           const Proposals::ProjectPolicy &policy, const std::shared_ptr<const Proposals::WorkspaceEditPlan> &plan,
                           const CancellationToken &lifetime, SourceReviewCommand &command) {
        if (!std::holds_alternative<std::monostate>(command.request) || !plan || policy.Project() != project ||
            lifetime.IsCancellationRequested())
            return false;
        command = {std::make_shared<const SourceReviewApplication>(SourceReviewApplication{decisions, policy, plan}), lifetime};
        return true;
    }

    /** @copydoc SourceReviewTransactions::Status */
    Proposals::SourceTransactionStatus SourceReviewTransactions::Status() const noexcept {
        const bool groupUndo = batch_.CanUndo() && std::ranges::all_of(batch_.Items(), [](const auto &item) {
            return !item.changed || item.snapshot.IsCurrent() || item.snapshot.IsCurrentInPlaceSave();
        });
        const bool renameUndo = renamed_.IsCurrent() && feedback_ != Feedback::RenameRecovery;
        const bool fileGroupUndo = fileGroup_ && CanUndoFileGroup(*fileGroup_) && TrashReceiptsCurrent(*fileGroup_, fileGroupTrash_);
        return {feedback_,
                !preparing_ && (groupUndo || draft_.IsCurrent() || fileGroupUndo || renameUndo || deleted_.has_value()),
                audit_,
                auditWrite_.has_value(),
                auditHistoryError_,
                Disposition()};
    }

    /** @copydoc SourceReviewTransactions::IsAppliedSource */
    bool SourceReviewTransactions::IsAppliedSource(const SourceDocumentSnapshot &source) const noexcept {
        if (!audit_ || reverted_ || !source.IsCurrent())
            return false;
        const auto matches = [&source](const SourceDocumentSnapshot &candidate) {
            return source.SharesStateWith(candidate);
        };
        const auto &edits = fileGroup_ ? fileGroup_->edits : batch_;
        if (std::ranges::any_of(edits.Items(), [&matches](const SourceBatchItem &item) {
            return item.changed && matches(item.snapshot);
        }))
            return true;
        if (fileGroup_)
            return std::ranges::any_of(fileGroup_->drafts, matches) || std::ranges::any_of(fileGroup_->renames, matches);
        return matches(draft_) || matches(renamed_);
    }

    /** @copydoc SourceReviewTransactions::CaptureSavedReview */
    Result<SavedSourceReview> SourceReviewTransactions::CaptureSavedReview(const SourceDocumentService &documents) const {
        using Output = Result<SavedSourceReview>;
        const auto stale = [] {
            return Output::Failure(MakeError(Proposals::Errors::StaleBase));
        };
        if (!audit_ || preparing_ || Disposition() != Proposals::SourceReviewDisposition::Saved)
            return stale();
        SavedSourceReview receipt{.audit = audit_};
        const auto capture = [&](const SourceDocumentSnapshot &source) {
            return CaptureSavedSource(documents, source, receipt.sources);
        };
        const auto removed = [&](const SourceDocumentSnapshot &source) {
            receipt.removed.push_back(source.Identity().key.source);
        };
        const auto &edits = fileGroup_ ? fileGroup_->edits : batch_;
        if (!std::ranges::all_of(edits.Items(), [&](const SourceBatchItem &item) {
            return !item.changed || capture(item.snapshot);
        }))
            return stale();
        if (fileGroup_ && !CaptureSavedFileGroup(documents, *fileGroup_, fileGroupTrash_, receipt))
            return stale();
        for (const auto *source : {&draft_, &renamed_})
            if (source->Revision() && !capture(*source))
                return stale();
        if (beforeRename_.Revision())
            removed(beforeRename_);
        if (deleted_)
            removed(deleted_->source);
        if (receipt.sources.empty() && receipt.removed.empty())
            return stale();
        if (!validationLifetime_) {
            try {
                validationLifetime_ = std::make_shared<const SourceReviewValidationLifetime>();
            } catch (const std::bad_alloc &) {
                return Output::Failure(MakeError(Proposals::Errors::Bounds));
            }
        }
        receipt.lifetime = validationLifetime_;
        return Output::Success(std::move(receipt));
    }

    /** @copydoc SourceReviewTransactions::PublishAudit */
    void SourceReviewTransactions::PublishAudit(std::shared_ptr<const Proposals::SourceReviewAudit> audit) noexcept {
        validationLifetime_.reset();
        audit_ = std::move(audit);
        reverted_ = false;
        auditSequence_ = 0;
        auditWriteRequested_ = false;
    }

    /** @copydoc SourceReviewTransactions::MarkUndone */
    void SourceReviewTransactions::MarkUndone() noexcept {
        validationLifetime_.reset();
        reverted_ = true;
        feedback_ = Feedback::Undone;
    }

    /** @copydoc SourceReviewTransactions::Disposition */
    Proposals::SourceReviewDisposition SourceReviewTransactions::Disposition() const noexcept {
        using enum Proposals::SourceReviewDisposition;
        if (reverted_)
            return Reverted;
        if (committedFileOutcome_)
            return *committedFileOutcome_;
        if (fileGroup_)
            return FileGroupDisposition(*fileGroup_);
        const auto &structuralBuffer = draft_.Revision() ? draft_ : renamed_;
        if (structuralBuffer.Revision()) {
            if (structuralBuffer.WasSavedInPlace())
                return Saved;
            return structuralBuffer.IsCurrent() ? Applied : Stale;
        }
        if (batch_.Items().empty()) {
            const auto previous = audit_ ? audit_->disposition : Historical;
            return previous == Applied ? Stale : previous;
        }
        bool sawSave{};
        bool needsSave{};
        for (const auto &item : batch_.Items()) {
            if (!item.changed)
                continue;
            if (item.snapshot.WasSavedInPlace()) {
                sawSave = true;
                continue;
            }
            if (!item.snapshot.IsCurrent())
                return Stale;
            needsSave = true;
        }
        return sawSave && !needsSave ? Saved : Applied;
    }

    /** @copydoc SourceReviewTransactions::QueueUndo */
    bool SourceReviewTransactions::QueueUndo(const CancellationToken &lifetime, SourceReviewCommand &command) const {
        if (!std::holds_alternative<std::monostate>(command.request) || !Status().canUndo || lifetime.IsCancellationRequested())
            return false;
        try {
            auto receipt = std::make_shared<const SourceReviewUndoRequest>(
                SourceReviewUndoRequest{.edits = batch_,
                                        .draft = draft_,
                                        .fileGroup = fileGroup_,
                                        .rename = renamed_,
                                        .deletion = deleted_ ? deleted_->source : SourceDocumentSnapshot{}});
            command = {std::move(receipt), lifetime};
        } catch (const std::bad_alloc &) {
            return false;
        }
        return true;
    }

    /** @copydoc SourceReviewTransactions::Process */
    bool SourceReviewTransactions::Process(const SourceReviewCommand &command, SourceDocumentService &documents, const JobSystem *jobs,
                                           const std::filesystem::path &root, DurableFileSystem *files, SourceFileOpenService *open,
                                           const ProjectMutationCoordinator *mutations) {
        if (const auto *apply = std::get_if<std::shared_ptr<const SourceReviewApplication>>(&command.request)) {
            Start(*apply, jobs, root, files, command.lifetime);
            return true;
        }
        const auto *request = std::get_if<std::shared_ptr<const SourceReviewUndoRequest>>(&command.request);
        if (!request || !*request)
            return false;
        if (preparing_)
            return true;
        const auto &undo = **request;
        if (const auto &group = undo.fileGroup) {
            if (group->renames.empty() && !group->deletions)
                UndoDraftGroup(group, open, files, command.lifetime);
            else
                StartGroupRestore(group, jobs, root, files, command.lifetime);
        } else if (undo.draft.Revision())
            UndoDraft(undo.draft, open, files, command.lifetime);
        else if (undo.rename.Revision())
            StartRenameRestore(undo.rename, jobs, root, files, command.lifetime);
        else if (undo.deletion.Revision())
            UndoDelete(undo.deletion, open, files, mutations, command.lifetime);
        else
            Undo(undo.edits, documents, command.lifetime);
        return true;
    }

    /** @copydoc SourceReviewTransactions::StartRenameRestore */
    void SourceReviewTransactions::StartRenameRestore(const SourceDocumentSnapshot &receipt, const JobSystem *jobs,
                                                      const std::filesystem::path &root, const DurableFileSystem *files,
                                                      const CancellationToken &lifetime) {
        if (lifetime.IsCancellationRequested()) {
            feedback_ = Feedback::Cancelled;
            return;
        }
        if (feedback_ == Feedback::RenameRecovery)
            return;
        feedback_ = Feedback::Conflict;
        if (!renamed_.SharesStateWith(receipt) || !renamed_.IsCurrent())
            return;
        feedback_ = Feedback::UndoFailed;
        if (!jobs || !files)
            return;
        try {
            auto output = std::make_shared<std::optional<Candidate>>();
            auto job =
                jobs->SubmitResult({.parentCancellation = lifetime, .priority = JobPriority::Interactive, .resource = JobResource::Io},
                                   [restore = RenameRestore{renamed_, beforeRename_, {}}, output, root,
                                    files](const CancellationToken &stop) mutable {
                auto disk = SourceBatchDiskEvidence::Capture(root, std::span{&restore.current, 1}, *files, stop);
                if (disk.HasError())
                    return Result<void>::Failure(std::move(disk).ErrorValue());
                restore.disk = std::move(disk).Value();
                output->emplace(std::move(restore));
                return Result<void>::Success();
            });
            if (job.HasValue()) {
                preparing_.emplace(Preparation{std::move(job).Value(), lifetime, std::move(output), Feedback::UndoFailed});
                feedback_ = Feedback::Preparing;
            }
        } catch (const std::bad_alloc &) {
            // A rejected preparation retains the last committed rename receipt.
        }
    }

    /** @copydoc SourceReviewTransactions::StartGroupRestore */
    void SourceReviewTransactions::StartGroupRestore(const std::shared_ptr<const SourceFileReviewBatch> &receipt, const JobSystem *jobs,
                                                     const std::filesystem::path &root, const DurableFileSystem *files,
                                                     const CancellationToken &lifetime) {
        feedback_ = Feedback::Conflict;
        if (fileGroup_ != receipt || !CanUndoFileGroup(*receipt) || !TrashReceiptsCurrent(*receipt, fileGroupTrash_))
            return;
        feedback_ = lifetime.IsCancellationRequested() ? Feedback::Cancelled : Feedback::UndoFailed;
        if (!jobs || !files || feedback_ == Feedback::Cancelled)
            return;
        try {
            auto output = std::make_shared<std::optional<Candidate>>();
            auto job =
                jobs->SubmitResult({.parentCancellation = lifetime, .priority = JobPriority::Interactive, .resource = JobResource::Io},
                                   [receipt, output, root, files](const CancellationToken &stop) {
                GroupRestore restore{receipt, {}};
                restore.disk.reserve(receipt->renames.size());
                for (const auto &source : receipt->renames) {
                    auto disk = SourceBatchDiskEvidence::Capture(root, std::span{&source, 1}, *files, stop);
                    if (disk.HasError())
                        return Result<void>::Failure(std::move(disk).ErrorValue());
                    restore.disk.push_back(std::move(disk).Value());
                }
                output->emplace(std::move(restore));
                return Result<void>::Success();
            });
            if (job.HasValue()) {
                preparing_.emplace(Preparation{std::move(job).Value(), lifetime, std::move(output), Feedback::UndoFailed});
                feedback_ = Feedback::Preparing;
            }
        } catch (const std::bad_alloc &) {
            // The live group is still available after preparation failure.
        }
    }

    /** @copydoc SourceReviewTransactions::Start */
    void SourceReviewTransactions::Start(std::shared_ptr<const SourceReviewApplication> request, const JobSystem *jobs,
                                         const std::filesystem::path &root, const DurableFileSystem *files,
                                         const CancellationToken &lifetime) {
        if (preparing_)
            return;
        feedback_ = lifetime.IsCancellationRequested() ? Feedback::Cancelled : Feedback::ApplyFailed;
        if (feedback_ == Feedback::Cancelled || auditWrite_ || !jobs || !files || !request || !request->plan)
            return;
        try {
            auto output = std::make_shared<std::optional<Candidate>>();
            auto job =
                jobs->SubmitResult({.parentCancellation = lifetime, .priority = JobPriority::Interactive, .resource = JobResource::Io},
                                   [request = std::move(request), output, root, files](const CancellationToken &stop) {
                auto prepared = request->decisions.PrepareTransaction(request->policy, *request->plan, stop);
                if (prepared.HasError())
                    return Result<void>::Failure(std::move(prepared).ErrorValue());
                auto candidate = std::move(prepared).Value();
                if (const auto disk = candidate.ObserveDisk(root, *files, stop); disk.HasError())
                    return Result<void>::Failure(disk.ErrorValue());
                output->emplace(std::move(candidate));
                return Result<void>::Success();
            });
            if (job.HasValue()) {
                preparing_.emplace(Preparation{std::move(job).Value(), lifetime, std::move(output)});
                feedback_ = Feedback::Preparing;
            }
        } catch (const std::bad_alloc &) {
            // No owner mutation or receipt publication occurs on admission failure.
        }
    }

    /** @copydoc SourceReviewTransactions::Poll */
    bool SourceReviewTransactions::Poll(SourceDocumentService &documents, DurableFileSystem *files, SourceFileOpenService *open,
                                        WorkspacePanelHost *host, const ProjectMutationCoordinator *mutations) {
        // The outstanding writer owns the current audit sequence until its result is consumed.
        if (!preparing_ || auditWrite_)
            return false;
        const auto job = preparing_->job.Snapshot();
        if (!job || !job->terminalResult)
            return false;
        auto preparation = std::move(*preparing_);
        preparing_.reset();
        if (preparation.lifetime.IsCancellationRequested() || job->state == JobState::Cancelled) {
            feedback_ = Feedback::Cancelled;
            return false;
        }
        if (const auto &error = job->terminalResult->error; error || !*preparation.output || !files) {
            feedback_ = error ? FailureFeedback(*error, preparation.failure) : preparation.failure;
            return false;
        }
        if (const auto *restore = std::get_if<RenameRestore>(&**preparation.output))
            return CommitRenameRestore(*restore, open, *files, mutations, preparation.lifetime);
        if (const auto *restore = std::get_if<GroupRestore>(&**preparation.output))
            return CommitGroupRestore(*restore, open, *files, mutations, preparation.lifetime);
        auto &review = std::get<Proposals::PreparedSourceReview>(**preparation.output);
        if (auto operation = std::move(review).TakeSingleFileOperation()) {
            if (auto *creation = std::get_if<Proposals::PreparedSourceCreate>(&*operation))
                return CommitDraft(*creation, open, host, *files, preparation.lifetime);
            if (auto *rename = std::get_if<Proposals::PreparedSourceRename>(&*operation))
                return CommitRename(*rename, open, *files, mutations, preparation.lifetime);
            return CommitDelete(std::get<Proposals::PreparedSourceDelete>(*operation), open, *files, mutations, preparation.lifetime);
        }
        std::shared_ptr<SourceFileReviewBatch> fileGroup;
        std::vector<SourceReviewTrashEntry> trash;
        if (!review.FileOperations().empty()) {
            feedback_ = Feedback::ApplyFailed;
            if (!open)
                return false;
            try {
                fileGroup = std::make_shared<SourceFileReviewBatch>();
            } catch (const std::bad_alloc &) {
                return false;
            }
        }
        auto applied = fileGroup ? CommitReviewedFileGroup(review, *open, *files, mutations, preparation.lifetime, trash)
                                 : review.CommitObserved(documents, *files, preparation.lifetime);
        if (applied.HasError()) {
            const auto &error = applied.ErrorValue();
            feedback_ = error.code.Value() == SourceDocumentErrors::SaveOutcomeUnknown.code.Value()
                            ? Feedback::FileGroupRecovery
                            : FailureFeedback(error, Feedback::ApplyFailed);
            return false;
        }
        auto outcome = std::move(applied).Value();
        if (fileGroup)
            *fileGroup = {std::move(outcome.batch), std::move(outcome.drafts), std::move(outcome.renames), std::move(outcome.renamedFrom),
                          outcome.deletions};
        batch_ = fileGroup ? SourceEditBatch{} : std::move(outcome.batch);
        fileGroup_ = std::move(fileGroup);
        fileGroupTrash_.swap(trash);
        draft_ = {};
        renamed_ = {};
        beforeRename_ = {};
        deleted_.reset();
        committedFileOutcome_.reset();
        PublishAudit(std::move(outcome.audit));
        feedback_ = Feedback::Applied;
        if (host && fileGroup_) {
            for (const auto &draft : fileGroup_->drafts)
                static_cast<void>(host->OpenDocument(draft.Identity().key));
        }
        return true;
    }

    /** @copydoc SourceReviewTransactions::CommitDraft */
    bool SourceReviewTransactions::CommitDraft(Proposals::PreparedSourceCreate &creation, SourceFileOpenService *open,
                                               WorkspacePanelHost *host, const DurableFileSystem &files,
                                               const CancellationToken &lifetime) {
        feedback_ = Feedback::ApplyFailed;
        if (!open)
            return false;
        // A portable alias or redirected parent can appear after the worker observed a vacant path.
        if (Proposals::ObserveSourceDestination(creation.file.path, open->ProjectRoot(), files, lifetime) !=
            Proposals::SourcePathState::Absent) {
            feedback_ = lifetime.IsCancellationRequested() ? Feedback::Cancelled : Feedback::Conflict;
            return false;
        }
        const DocumentOpenKey key{DocumentKind::Source, creation.file.path};
        auto staged = open->StageNew(creation.file.path, std::move(creation.file.text), lifetime);
        if (staged.HasError()) {
            feedback_ = FailureFeedback(staged.ErrorValue(), Feedback::ApplyFailed);
            return false;
        }
        if (host) {
            const auto instance = staged.Value().Identity().instance;
            bool presented{};
            try {
                presented = host->OpenDocument(key).HasValue();
            } catch (const std::bad_alloc &) {
                // A partially inserted tab is reconciled from the registry below.
            }
            if (!presented) {
                static_cast<void>(open->CloseDocument(instance, true));
                host->RefreshDocuments();
                return false;
            }
        }
        draft_ = std::move(staged).Value();
        fileGroup_.reset();
        fileGroupTrash_.clear();
        renamed_ = {};
        beforeRename_ = {};
        deleted_.reset();
        batch_ = {};
        committedFileOutcome_.reset();
        PublishAudit(std::move(creation.audit));
        feedback_ = Feedback::Applied;
        return true;
    }

    /** @copydoc SourceReviewTransactions::CommitDelete */
    bool SourceReviewTransactions::CommitDelete(Proposals::PreparedSourceDelete &deletion, SourceFileOpenService *open,
                                                DurableFileSystem &files, const ProjectMutationCoordinator *mutations,
                                                const CancellationToken &lifetime) {
        feedback_ = Feedback::ApplyFailed;
        if (!open || !mutations)
            return false;
        const auto &root = open->ProjectRoot();
        const auto identity = deletion.source.Identity();
        const auto current = open->Documents().Snapshot(identity.instance);
        if (current.HasError() || !deletion.source.SharesStateWith(current.Value()) || deletion.source.Dirty()) {
            feedback_ = Feedback::Conflict;
            return false;
        }
        const auto project = mutations->TryAcquire({root, ProjectMutationOwner::Asset, "source-review-trash"});
        if (project.HasError())
            return false;
        const auto path = deletion.disk.RecheckSingle(root, deletion.source, files, lifetime);
        if (path.HasError()) {
            feedback_ = FailureFeedback(path.ErrorValue(), Feedback::ApplyFailed);
            return false;
        }
        auto lockPath = path.Value();
        lockPath += ".horo-source.lock";
        const auto lease = files.TryAcquireExclusive(lockPath, "horo.source_document");
        if (lease.HasError())
            return false;
        const auto trash = PrepareTrash(root, files);
        if (trash.HasError())
            return false;
        const auto manifest = trash.Value() / "source-review-manifest";
        const auto saved = trash.Value() / "payload";
        bool ownsManifest{};
        if (!WriteTrashManifest(files, manifest, identity.key.source, ownsManifest)) {
            RetireEmptyTrash(files, manifest, trash.Value(), ownsManifest);
            return false;
        }
        DeletedSource receipt{deletion.source, path.Value(), saved, manifest, {}, TrashFileIdentity(files, manifest)};
        if (const auto latest = deletion.disk.RecheckSingle(root, deletion.source, files, lifetime); latest.HasError()) {
            feedback_ = FailureFeedback(latest.ErrorValue(), Feedback::ApplyFailed);
            RetireEmptyTrash(files, manifest, trash.Value(), ownsManifest);
            return false;
        }
        if (lifetime.IsCancellationRequested()) {
            RetireEmptyTrash(files, manifest, trash.Value(), ownsManifest);
            feedback_ = Feedback::Cancelled;
            return false;
        }
        const auto moved = MoveObserved(files, path.Value(), saved);
        if (!moved.visible) {
            if (moved.refusal != Feedback::None)
                feedback_ = moved.refusal;
            RetireEmptyTrash(files, manifest, trash.Value(), ownsManifest);
            return false;
        }
        bool closed{};
        if (moved.durable)
            receipt.payloadIdentity = TrashFileIdentity(files, saved);
        // As in grouped moves, cancellation still rolls the path back until document publication begins.
        if (lifetime.IsCancellationRequested()) {
            feedback_ = Feedback::Cancelled;
        } else if (receipt.payloadIdentity && deletion.source.IsCurrent()) {
            try {
                closed = open->CloseDocument(identity.instance).HasValue();
            } catch (const std::bad_alloc &) {
                // Restore the original name if document retirement could not finish.
            }
        }
        if (!closed) {
            const auto restored = MoveObserved(files, saved, path.Value());
            if (restored.visible) {
                if (restored.durable)
                    RetireEmptyTrash(files, manifest, trash.Value(), ownsManifest);
                else
                    feedback_ = Feedback::DeleteRecovery;
                return false;
            }
        }
        batch_ = {};
        draft_ = {};
        fileGroup_.reset();
        fileGroupTrash_.clear();
        renamed_ = {};
        beforeRename_ = {};
        deleted_.reset();
        if (closed)
            deleted_.emplace(std::move(receipt));
        committedFileOutcome_ = closed ? Proposals::SourceReviewDisposition::Saved : Proposals::SourceReviewDisposition::Stale;
        PublishAudit(std::move(deletion.audit));
        feedback_ = closed ? Feedback::Deleted : Feedback::DeleteRecovery;
        return true;
    }

    /** @copydoc SourceReviewTransactions::CommitRename */
    bool SourceReviewTransactions::CommitRename(Proposals::PreparedSourceRename &rename, SourceFileOpenService *open,
                                                DurableFileSystem &files, const ProjectMutationCoordinator *mutations,
                                                const CancellationToken &lifetime) {
        feedback_ = Feedback::ApplyFailed;
        if (!open || !mutations)
            return false;
        auto moved =
            MoveReviewSource(*open, *mutations, rename.source, rename.destination, std::move(rename.text), rename.disk, files, lifetime);
        if (moved.HasError()) {
            feedback_ = RenameFailure(moved.ErrorValue(), Feedback::ApplyFailed);
            return false;
        }
        batch_ = {};
        draft_ = {};
        fileGroup_.reset();
        fileGroupTrash_.clear();
        renamed_ = std::move(moved).Value();
        beforeRename_ = std::move(rename.source);
        deleted_.reset();
        committedFileOutcome_.reset();
        if (!renamed_.Dirty())
            committedFileOutcome_ = Proposals::SourceReviewDisposition::Saved;
        PublishAudit(std::move(rename.audit));
        feedback_ = Feedback::Renamed;
        return true;
    }

    /** @copydoc SourceReviewTransactions::CommitRenameRestore */
    bool SourceReviewTransactions::CommitRenameRestore(const RenameRestore &restore, SourceFileOpenService *open, DurableFileSystem &files,
                                                       const ProjectMutationCoordinator *mutations, const CancellationToken &lifetime) {
        feedback_ = Feedback::UndoFailed;
        if (!open || !mutations)
            return false;
        try {
            const auto restored = MoveReviewSource(*open, *mutations, restore.current, restore.original.Identity().key.source,
                                                   std::string{restore.original.Text()}, restore.disk, files, lifetime);
            if (restored.HasError()) {
                feedback_ = RenameFailure(restored.ErrorValue(), Feedback::UndoFailed);
                if (feedback_ == Feedback::RenameRecovery) {
                    validationLifetime_.reset();
                    committedFileOutcome_ = Proposals::SourceReviewDisposition::Stale;
                    renamed_ = {};
                    beforeRename_ = {};
                }
                return false;
            }
            renamed_ = {};
            beforeRename_ = {};
            MarkUndone();
            return true;
        } catch (const std::bad_alloc &) {
            return false;
        }
    }

    /** @copydoc SourceReviewTransactions::CommitGroupRestore */
    bool SourceReviewTransactions::CommitGroupRestore(const GroupRestore &restore, SourceFileOpenService *open, DurableFileSystem &files,
                                                      const ProjectMutationCoordinator *mutations, const CancellationToken &lifetime) {
        feedback_ = Feedback::Conflict;
        if (fileGroup_ != restore.receipt || !CanUndoFileGroup(*restore.receipt) ||
            !TrashReceiptsCurrent(*restore.receipt, fileGroupTrash_))
            return false;
        feedback_ = Feedback::UndoFailed;
        if (!open || !mutations)
            return false;
        const auto lease = mutations->TryAcquire({open->ProjectRoot(), ProjectMutationOwner::Asset, "source-review-group"});
        if (lease.HasError())
            return false;
        std::vector<SourceReviewTrashRestore> trash;
        try {
            trash.reserve(fileGroupTrash_.size());
            for (const auto &entry : fileGroupTrash_)
                trash.push_back({entry.source, entry.payload, *entry.payloadIdentity});
        } catch (const std::bad_alloc &) {
            return false;
        }
        if (const auto refusal = CheckDraftDestinations(restore.receipt->drafts, *open, &files, lifetime); refusal != Feedback::None) {
            feedback_ = refusal;
            return false;
        }
        const auto undone = open->UndoReviewedFiles(*restore.receipt, lifetime, restore.disk, &files, trash);
        if (undone.HasError()) {
            const auto &error = undone.ErrorValue();
            feedback_ = FailureFeedback(error, Feedback::UndoFailed);
            if (error.code.Value() == SourceDocumentErrors::SaveOutcomeUnknown.code.Value()) {
                feedback_ = Feedback::FileGroupRecovery;
                validationLifetime_.reset();
                committedFileOutcome_ = Proposals::SourceReviewDisposition::Stale;
                fileGroup_.reset();
                fileGroupTrash_.clear();
            }
            return false;
        }
        for (const auto &entry : fileGroupTrash_) {
            try {
                const bool ownsManifest = entry.manifestIdentity && TrashFileIdentity(files, entry.manifest) == entry.manifestIdentity;
                RetireEmptyTrash(files, entry.manifest, entry.payload.parent_path(), ownsManifest);
            } catch (...) {
                // Already-restored files stay published if Trash metadata cannot be retired.
            }
        }
        fileGroup_.reset();
        fileGroupTrash_.clear();
        MarkUndone();
        return true;
    }

    /** @copydoc SourceReviewTransactions::UpdateAuditHistory */
    void SourceReviewTransactions::UpdateAuditHistory(const JobSystem *jobs, const std::filesystem::path &root,
                                                      const ProjectMutationCoordinator *mutations, DurableFileSystem *files) {
        if (auditRead_) {
            if (const auto snapshot = auditRead_->job.Snapshot(); snapshot && snapshot->terminalResult) {
                if (!audit_) {
                    auditHistoryError_ = snapshot->state != JobState::Succeeded;
                    audit_ = std::move(*auditRead_->latest);
                }
                auditRead_.reset();
            }
        }
        PollHistoryWrite();
        if (auditWriteRequested_ && !auditWrite_ && Disposition() != scheduledDisposition_)
            RecordAppliedAudit(jobs, root, mutations, files);
        BeginHistoryRead(jobs, root);
    }

    /** @copydoc SourceReviewTransactions::PollHistoryWrite */
    void SourceReviewTransactions::PollHistoryWrite() {
        if (!auditWrite_)
            return;
        const auto snapshot = auditWrite_->job.Snapshot();
        if (!snapshot || !snapshot->terminalResult)
            return;
        auditHistoryError_ = snapshot->state != JobState::Succeeded;
        auditSequence_ = *auditWrite_->sequence;
        auditWrite_.reset();
    }

    /** @copydoc SourceReviewTransactions::BeginHistoryRead */
    void SourceReviewTransactions::BeginHistoryRead(const JobSystem *jobs, const std::filesystem::path &root) {
        if (auditReadRequested_ || !jobs || root.empty())
            return;
        auditReadRequested_ = true;
        try {
            auto latest = std::make_shared<std::shared_ptr<const Proposals::SourceReviewAudit>>();
            auto job = jobs->SubmitResult({.priority = JobPriority::Background, .resource = JobResource::Io},
                                          [root, latest](const CancellationToken &stop) {
                auto history = ReadSourceReviewHistory(root, stop);
                if (history.HasError())
                    return Result<void>::Failure(history.ErrorValue());
                *latest = std::move(history).Value();
                return Result<void>::Success();
            });
            if (job.HasValue()) {
                auditRead_.emplace(HistoryRead{std::move(job).Value(), std::move(latest)});
                return;
            }
        } catch (const std::bad_alloc &) {
            // Reading attribution is independent from admitting live source documents.
        }
        auditHistoryError_ = true;
    }

    /** @copydoc SourceReviewTransactions::DrainAuditHistory */
    bool SourceReviewTransactions::DrainAuditHistory(const JobSystem *jobs, const std::filesystem::path &root,
                                                     const ProjectMutationCoordinator *mutations, DurableFileSystem *files) {
        constexpr JoinOptions join{WaitPolicy::OwnerThreadBlockAllowed, Duration::FromMilliseconds(1000)};
        if (auditWrite_) {
            static_cast<void>(auditWrite_->job.Wait(join));
            PollHistoryWrite();
        }
        if (auditWrite_)
            return false;
        // The visible sequence is retained even if directory durability was not confirmed.
        if (auditWriteRequested_ && (auditHistoryError_ || Disposition() != scheduledDisposition_))
            RecordAppliedAudit(jobs, root, mutations, files);
        if (auditWrite_) {
            static_cast<void>(auditWrite_->job.Wait(join));
            PollHistoryWrite();
        }
        return !auditWrite_ && !auditHistoryError_;
    }

    /** @copydoc SourceReviewTransactions::RecordAppliedAudit */
    void SourceReviewTransactions::RecordAppliedAudit(const JobSystem *jobs, const std::filesystem::path &root,
                                                      const ProjectMutationCoordinator *mutations, DurableFileSystem *files) {
        if (!audit_ || auditWrite_ || !jobs || !mutations || !files)
            return;
        auditWriteRequested_ = true;
        scheduledDisposition_ = Disposition();
        try {
            auto sequence = std::make_shared<std::uint64_t>(auditSequence_);
            auto job = jobs->SubmitResult({.priority = JobPriority::Interactive, .resource = JobResource::Io},
                                          [root, record = audit_, mutations, files, sequence,
                                           disposition = scheduledDisposition_](const CancellationToken &stop) {
                auto stored = WriteSourceReviewHistory(root, *record, *sequence, disposition, *mutations, *files, stop);
                if (stored.HasError())
                    return Result<void>::Failure(std::move(stored).ErrorValue());
                *sequence = stored.Value().sequence;
                if (auto &error = stored.Value().durabilityError)
                    return Result<void>::Failure(std::move(*error));
                return Result<void>::Success();
            });
            if (job.HasValue()) {
                auditWrite_.emplace(HistoryWrite{std::move(job).Value(), std::move(sequence)});
                return;
            }
        } catch (const std::bad_alloc &) {
            // A storage submission failure leaves the exact live receipt and its undo available.
        }
        auditHistoryError_ = true;
    }

    /** @copydoc SourceReviewTransactions::Undo */
    void SourceReviewTransactions::Undo(const SourceEditBatch &receipt, SourceDocumentService &documents,
                                        const CancellationToken &lifetime) {
        if (lifetime.IsCancellationRequested()) {
            feedback_ = Feedback::Cancelled;
            return;
        }
        feedback_ = Feedback::Conflict;
        if (!batch_.SharesStateWith(receipt))
            return;
        const auto undone = documents.UndoBatch(batch_, lifetime);
        if (undone.HasError()) {
            feedback_ = FailureFeedback(undone.ErrorValue(), Feedback::UndoFailed);
            return;
        }
        batch_ = {};
        MarkUndone();
    }

    /** @copydoc SourceReviewTransactions::UndoDraft */
    void SourceReviewTransactions::UndoDraft(const SourceDocumentSnapshot &receipt, SourceFileOpenService *open,
                                             const DurableFileSystem *files, const CancellationToken &lifetime) {
        if (lifetime.IsCancellationRequested()) {
            feedback_ = Feedback::Cancelled;
            return;
        }
        feedback_ = Feedback::Conflict;
        if (!open || !draft_.SharesStateWith(receipt) || !draft_.IsCurrent())
            return;
        // Instance numbers can repeat in another workspace. Verify the draft owned by the service that will discard it.
        const auto instance = receipt.Identity().instance;
        if (const auto refusal = CheckDraftDestinations(std::span{&receipt, 1}, *open, files, lifetime); refusal != Feedback::None) {
            feedback_ = refusal;
            return;
        }
        const auto current = open->Documents().Snapshot(instance);
        if (current.HasError() || !current.Value().SharesStateWith(receipt))
            return;
        const auto undone = open->CloseDocument(instance, true);
        if (undone.HasError()) {
            feedback_ = FailureFeedback(undone.ErrorValue(), Feedback::UndoFailed);
            return;
        }
        draft_ = {};
        MarkUndone();
    }

    /** @copydoc SourceReviewTransactions::UndoDraftGroup */
    void SourceReviewTransactions::UndoDraftGroup(const std::shared_ptr<const SourceFileReviewBatch> &receipt, SourceFileOpenService *open,
                                                  const DurableFileSystem *files, const CancellationToken &lifetime) {
        if (lifetime.IsCancellationRequested()) {
            feedback_ = Feedback::Cancelled;
            return;
        }
        feedback_ = Feedback::Conflict;
        if (!open || !receipt || fileGroup_ != receipt)
            return;
        if (const auto refusal = CheckDraftDestinations(receipt->drafts, *open, files, lifetime); refusal != Feedback::None) {
            feedback_ = refusal;
            return;
        }
        const auto undone = open->UndoReviewedFiles(*receipt, lifetime);
        if (undone.HasError()) {
            feedback_ = FailureFeedback(undone.ErrorValue(), Feedback::UndoFailed);
            return;
        }
        fileGroup_.reset();
        fileGroupTrash_.clear();
        MarkUndone();
    }

    /** @copydoc SourceReviewTransactions::RestoreDeletedFile */
    Feedback SourceReviewTransactions::RestoreDeletedFile(DeletedSource &deleted, SourceFileOpenService &open, DurableFileSystem &files,
                                                          const ProjectMutationCoordinator &mutations, const CancellationToken &lifetime) {
        const auto &root = open.ProjectRoot();
        const auto key = deleted.source.Identity().key;
        const auto &relative = key.source.Value();
        if (root / std::u8string{relative.begin(), relative.end()} != deleted.original)
            return Feedback::Conflict;
        const auto project = mutations.TryAcquire({root, ProjectMutationOwner::Asset, "source-review-trash"});
        if (project.HasError())
            return Feedback::UndoFailed;
        const auto available = [&] {
            return Proposals::ObserveSourceDestination(key.source, root, files, lifetime) == Proposals::SourcePathState::Absent;
        };
        if (open.DocumentRegistry().Find(key) || !available())
            return lifetime.IsCancellationRequested() ? Feedback::Cancelled : Feedback::Conflict;
        auto lockPath = deleted.original;
        lockPath += ".horo-source.lock";
        const auto lease = files.TryAcquireExclusive(lockPath, "horo.source_document");
        if (lease.HasError())
            return Feedback::UndoFailed;
        const auto trash = deleted.payload.parent_path();
        // Filesystem callbacks can stage an unsaved draft while the original disk path is still vacant.
        if (!available() || TrashFileIdentity(files, deleted.payload) != deleted.payloadIdentity || open.DocumentRegistry().Find(key))
            return lifetime.IsCancellationRequested() ? Feedback::Cancelled : Feedback::Conflict;
        if (lifetime.IsCancellationRequested())
            return Feedback::Cancelled;

        const auto restored = MoveObserved(files, deleted.payload, deleted.original);
        if (restored.durable) {
            const bool ownsManifest = deleted.manifestIdentity && TrashFileIdentity(files, deleted.manifest) == deleted.manifestIdentity;
            RetireEmptyTrash(files, deleted.manifest, trash, ownsManifest);
            return Feedback::Undone;
        }
        if (!restored.visible)
            return restored.refusal == Feedback::None ? Feedback::Conflict : restored.refusal;
        const auto returned = MoveObserved(files, deleted.original, deleted.payload);
        if (returned.durable) {
            deleted.payloadIdentity = TrashFileIdentity(files, deleted.payload);
            if (deleted.payloadIdentity)
                return Feedback::UndoFailed;
        }
        return Feedback::DeleteRecovery;
    }

    /** @copydoc SourceReviewTransactions::UndoDelete */
    void SourceReviewTransactions::UndoDelete(const SourceDocumentSnapshot &receipt, SourceFileOpenService *open, DurableFileSystem *files,
                                              const ProjectMutationCoordinator *mutations, const CancellationToken &lifetime) {
        if (lifetime.IsCancellationRequested()) {
            feedback_ = Feedback::Cancelled;
            return;
        }
        feedback_ = Feedback::Conflict;
        if (!deleted_ || !deleted_->source.SharesStateWith(receipt))
            return;
        feedback_ = Feedback::UndoFailed;
        if (!open || !files || !mutations)
            return;
        try {
            feedback_ = RestoreDeletedFile(*deleted_, *open, *files, *mutations, lifetime);
            if (feedback_ == Feedback::Undone) {
                deleted_.reset();
                MarkUndone();
            } else if (feedback_ == Feedback::DeleteRecovery) {
                validationLifetime_.reset();
                deleted_.reset();
                committedFileOutcome_ = Proposals::SourceReviewDisposition::Stale;
            }
        } catch (const std::bad_alloc &) {
            // An allocation failure during admission leaves the Trash payload untouched.
        }
    }
}  // namespace Horo::Editor
