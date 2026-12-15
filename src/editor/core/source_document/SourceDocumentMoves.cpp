#include "Horo/Foundation/Platform.h"
#include "SourceDocumentInternal.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <span>
#include <type_traits>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Admits only a payload in a real attempt directory directly below this project's Trash. */
        bool IsSourceTrashPayload(const std::filesystem::path &root, const std::filesystem::path &payload) {
            const auto attempt = payload.parent_path();
            std::error_code error;
            return payload.filename() == "payload" && attempt.parent_path() == root / ".horo/local/trash" &&
                   attempt.filename().generic_u8string().starts_with(u8"source-review-") &&
                   std::filesystem::canonical(attempt, error) == attempt && !error;
        }

        /** @brief Confirms that no existing name occupies the exact or portable destination. */
        Result<void> RequireFreeSourceDestination(const std::filesystem::path &path, const DurableFileSystem &files,
                                                  const CancellationToken &stop) {
            constexpr auto MaximumDirectoryEntries = 8192;
            const auto entries = files.ListDirectory(path.parent_path(), MaximumDirectoryEntries, stop);
            if (entries.HasError())
                return Result<void>::Failure(entries.ErrorValue());
            const auto name = path.filename().generic_u8string();
            const auto fold = [](const char8_t byte) {
                return byte >= u8'A' && byte <= u8'Z' ? static_cast<char8_t>(byte + (u8'a' - u8'A')) : byte;
            };
            if (std::ranges::any_of(entries.Value(), [&](const auto &entry) {
                return std::ranges::equal(entry.name.generic_u8string(), name, {}, fold, fold);
            }))
                return Result<void>::Failure(MakeError(SourceDocumentErrors::SaveConflict));
            return Result<void>::Success();
        }

        /** @brief Retains native visibility even when directory synchronization fails or a provider throws. */
        const ErrorCodeDescriptor *MoveReviewedPath(DurableFileSystem &files, const std::filesystem::path &from,
                                                    const std::filesystem::path &to, AtomicFileReplacementReceipt &receipt) noexcept {
            try {
                const auto moved = files.MoveFileNoReplaceTracked(from, to, receipt);
                if (receipt.WasCommitted())
                    return moved.HasValue() ? nullptr : &SourceDocumentErrors::ReadFailed;
                if (moved.HasError()) {
                    const auto code = moved.ErrorValue().code.Value();
                    if (code == DurableFileErrors::CrossVolume.code.Value())
                        return &DurableFileErrors::CrossVolume;
                    if (code == DurableFileErrors::MoveUnsupported.code.Value())
                        return &DurableFileErrors::MoveUnsupported;
                }
            } catch (...) {
                // The receipt below still records a visible move if a provider threw after publication.
            }
            return receipt.WasCommitted() ? &SourceDocumentErrors::ReadFailed : &SourceDocumentErrors::SaveConflict;
        }

    }  // namespace

    /** @copydoc SourceDocumentService::Storage::StageRename */
    Result<SourceDocumentService::Storage::StagedMove> SourceDocumentService::Storage::StageRename(const RenameRequest &request,
                                                                                                   const CancellationToken cancellation,
                                                                                                   const std::size_t reservedBytes) {
        using Output = Result<StagedMove>;
        auto *record = FindCurrent(request.from);
        if (!record || record->root->identity.instance != request.to.instance || record->root->draft || record->root->saveUnconfirmed)
            return Output::Failure(MakeError(SourceDocumentErrors::Stale));
        const auto destination = Detail::SourcePath(projectRoot, request.to, request.destination);
        if (destination.HasError() || destination.Value() != request.destination || record->path == request.destination)
            return Output::Failure(MakeError(SourceDocumentErrors::SaveConflict));
        const SourceTextEdit edit{request.from.Revision(), 0, request.from.Text().size(), request.text};
        auto stage = StageBatchEdit(*record, edit, cancellation, reservedBytes);
        if (stage.HasError())
            return Output::Failure(stage.ErrorValue());
        auto prepared = std::move(stage).Value();
        auto next = Detail::NextRoot(*record->root);
        if (next.HasError())
            return Output::Failure(next.ErrorValue());
        auto renamed = std::move(next).Value();
        renamed->identity = request.to;
        renamed->text = prepared.next->text;
        prepared.next = std::move(renamed);
        return Output::Success({std::move(prepared), request.from, &request.disk, request.destination, {}, {}});
    }

    /** @copydoc SourceDocumentService::Storage::StageDelete */
    Result<SourceDocumentService::Storage::StagedMove> SourceDocumentService::Storage::StageDelete(const DeleteRequest &request) {
        using Output = Result<StagedMove>;
        auto *record = FindCurrent(request.from);
        if (!record || request.from.Dirty() || record->root->draft)
            return Output::Failure(MakeError(SourceDocumentErrors::Stale));
        if (!IsSourceTrashPayload(projectRoot, request.payload))
            return Output::Failure(MakeError(SourceDocumentErrors::SaveConflict));
        return Output::Success({{record, {}, {}}, request.from, &request.disk, request.payload, {}, {}});
    }

    /** @copydoc SourceDocumentService::Storage::StageTrashRestore */
    Result<SourceDocumentService::Storage::StagedMove> SourceDocumentService::Storage::StageTrashRestore(
        const SourceReviewTrashRestore &restore) const {
        using Output = Result<StagedMove>;
        const auto original = restore.original.Identity();
        if (restore.original.IsCurrent() || !original.IsValid() || !IsSourceTrashPayload(projectRoot, restore.payload))
            return Output::Failure(MakeError(SourceDocumentErrors::SaveConflict));
        const auto &name = original.key.source.Value();
        auto target = projectRoot / std::u8string{name.begin(), name.end()};
        const auto allowed = Detail::SourcePath(projectRoot, original, target);
        if (allowed.HasError() || allowed.Value() != target)
            return Output::Failure(MakeError(SourceDocumentErrors::SaveConflict));
        return Output::Success({{}, restore.original, nullptr, std::move(target), {}, {}, &restore});
    }

    /** @copydoc SourceDocumentService::Storage::LockMove */
    Result<void> SourceDocumentService::Storage::LockMove(StagedMove &rename, DurableFileSystem &files,
                                                          const CancellationToken cancellation) const {
        const auto free = RequireFreeSourceDestination(rename.destination, files, cancellation);
        if (free.HasError())
            return free;
        if (!rename.restore) {
            auto sourceLock = rename.From();
            sourceLock += ".horo-source.lock";
            auto source = files.TryAcquireExclusive(sourceLock, "horo.source_document");
            if (source.HasError())
                return Result<void>::Failure(source.ErrorValue());
            rename.sourceLease = std::move(source).Value();
        }
        // A Trash attempt is privately reserved by the project mutation owner.
        if (!rename.edit.next && !rename.restore)
            return Result<void>::Success();
        auto targetLock = rename.destination;
        targetLock += ".horo-source.lock";
        auto target = files.TryAcquireExclusive(targetLock, "horo.source_document");
        if (target.HasError())
            return Result<void>::Failure(target.ErrorValue());
        rename.destinationLease = std::move(target).Value();
        return Result<void>::Success();
    }

    /** @copydoc SourceDocumentService::Storage::TrySourceMove */
    const ErrorCodeDescriptor *SourceDocumentService::Storage::TrySourceMove(const StagedMove &move, DurableFileSystem &files,
                                                                             AtomicFileReplacementReceipt &receipt,
                                                                             const CancellationToken cancellation) const noexcept {
        using namespace SourceDocumentErrors;
        try {
            if (cancellation.IsCancellationRequested())
                return &Cancelled;
            if (move.edit.next || move.restore) {
                const auto identity = move.restore ? move.source.Identity() : move.edit.next->identity;
                const auto destination = Detail::SourcePath(projectRoot, identity, move.destination);
                if (destination.HasError() || destination.Value() != move.destination)
                    return &SaveConflict;
            } else if (!IsSourceTrashPayload(projectRoot, move.destination)) {
                return &SaveConflict;
            }
            if (RequireFreeSourceDestination(move.destination, files, cancellation).HasError())
                return cancellation.IsCancellationRequested() ? &Cancelled : &SaveConflict;
            if (move.restore) {
                if (!IsSourceTrashPayload(projectRoot, move.From()))
                    return &SaveConflict;
                const auto entry = files.InspectEntry(move.From());
                if (entry.HasError() || !entry.Value() || entry.Value()->kind != FileEntryKind::RegularFile ||
                    entry.Value()->hardLinks != 1 || entry.Value()->identity != move.restore->identity)
                    return &SaveConflict;
            } else if (move.disk->RecheckSingle(projectRoot, move.source, files, cancellation).HasError()) {
                return cancellation.IsCancellationRequested() ? &Cancelled : &SaveConflict;
            }
            return MoveReviewedPath(files, move.From(), move.destination, receipt);
        } catch (const std::bad_alloc &) {
            return &TooLarge;
        } catch (...) {
            return &ReadFailed;
        }
    }

    /** @copydoc SourceDocumentService::Storage::MoveSources */
    Result<void> SourceDocumentService::Storage::MoveSources(const std::span<StagedMove> renames, DurableFileSystem &files,
                                                             const CancellationToken cancellation, const SourceBatchDiskEvidence *evidence,
                                                             const StagedBatch *edits, const std::span<const DraftRequest> drafts) const {
        std::size_t visible{};
        const ErrorCodeDescriptor *failure{};
        for (const auto &move : renames) {
            AtomicFileReplacementReceipt receipt;
            failure = TrySourceMove(move, files, receipt, cancellation);
            visible += static_cast<std::size_t>(receipt.WasCommitted());
            if (failure)
                break;
        }
        if (!failure) {
            try {
                const auto vacant = [&](const DraftRequest &draft) {
                    const auto path = Detail::SourcePath(projectRoot, draft.identity, draft.path);
                    return path.HasValue() && path.Value() == draft.path &&
                           RequireFreeSourceDestination(draft.path, files, cancellation).HasValue();
                };
                const bool editsChanged =
                    edits && !edits->items.empty() && VerifyBatchEvidence(*edits, *evidence, files, cancellation).HasError();
                if (editsChanged || !std::ranges::all_of(drafts, vacant))
                    failure =
                        cancellation.IsCancellationRequested() ? &SourceDocumentErrors::Cancelled : &SourceDocumentErrors::SaveConflict;
            } catch (...) {
                failure = &SourceDocumentErrors::ReadFailed;
            }
        }
        if (!failure && cancellation.IsCancellationRequested())
            failure = &SourceDocumentErrors::Cancelled;
        if (!failure)
            return Result<void>::Success();
        while (visible > 0) {
            const auto &move = renames[--visible];
            AtomicFileReplacementReceipt restored;
            if (MoveReviewedPath(files, move.destination, move.From(), restored))
                failure = &SourceDocumentErrors::SaveOutcomeUnknown;
        }
        return Result<void>::Failure(MakeError(*failure));
    }

    /** @copydoc SourceDocumentService::Storage::PublishMoves */
    void SourceDocumentService::Storage::PublishMoves(const std::span<StagedMove> moves) noexcept {
        bool deleted{};
        for (auto &rename : moves) {
            if (rename.restore)
                continue;
            auto &edit = rename.edit;
            if (!edit.next) {
                deleted = true;
                continue;
            }
            if (edit.history)
                CommitHistory(*edit.record, std::move(*edit.history));
            edit.record->path.swap(rename.destination);
            edit.record->Publish(std::move(edit.next));
        }
        if (deleted) {
            static_assert(std::is_nothrow_move_assignable_v<Record>);
            std::erase_if(records, [&](const auto &record) noexcept {
                const auto snapshot = SourceDocumentSnapshot{record.root};
                if (!std::ranges::any_of(moves, [&](const auto &move) {
                    return move.source.SharesStateWith(snapshot);
                }))
                    return false;
                record.Revoke();
                return true;
            });
        }
    }

    /** @copydoc SourceDocumentService::RenameReviewed */
    Result<SourceDocumentSnapshot> SourceDocumentService::RenameReviewed(const RenameRequest &request, DurableFileSystem &files,
                                                                         const CancellationToken cancellation) {
        using Output = Result<SourceDocumentSnapshot>;
        try {
            if (const auto access = CheckAccess(); access.HasError())
                return Output::Failure(access.ErrorValue());
            auto staged = storage_->StageRename(request, cancellation, 0);
            if (staged.HasError())
                return Output::Failure(staged.ErrorValue());
            auto rename = std::move(staged).Value();
            auto result = Output::Success(SourceDocumentSnapshot{rename.edit.next});
            Detail::SourcePublicationGuard guard{storage_->saving};
            if (const auto locked = storage_->LockMove(rename, files, cancellation); locked.HasError())
                return Output::Failure(locked.ErrorValue());
            const std::span group{&rename, 1};
            if (const auto moved = storage_->MoveSources(group, files, cancellation); moved.HasError())
                return Output::Failure(moved.ErrorValue());
            storage_->PublishMoves(group);
            return result;
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(SourceDocumentErrors::TooLarge));
        }
    }

}  // namespace Horo::Editor
