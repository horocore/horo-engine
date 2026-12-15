#pragma once

/** @file CloudSaveReplayQueue.h
 * @brief Bounded durable replay policy for Save-owned cloud mutation intents.
 */

#include "Horo/Application/CloudSaveTransport.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Runtime/Save/SaveSlotLifecycle.h"

#include <filesystem>
#include <span>
#include <vector>

namespace Horo::Application {
    /** @brief Reconciling includes interrupted attempts whose provider outcome is unknown. */
    enum class CloudSaveReplayState : std::uint8_t {
        Pending,
        Reconciling,
        Confirmed,
        Failed,
        Expired,
        Superseded
    };

    /** @brief Owner decision after verifying the exact request, precondition and any remote effect. */
    enum class CloudSaveReplayOutcome : std::uint8_t {
        Confirmed,
        PermanentFailure,
        ProvenNotCommitted,
        Unknown
    };

    /** @brief Persistent schedule for one immutable journal entry. All times are trusted host Unix milliseconds. */
    struct CloudSaveReplayRecord final {
        Runtime::SaveCloudMutationId mutation;
        Runtime::SaveGameSlotId slot;
        std::uint64_t due{};
        std::uint64_t expires{};
        std::uint8_t attempts{};
        std::uint8_t maximumAttempts{};
        CloudSaveReplayState state{CloudSaveReplayState::Pending};

        [[nodiscard]] bool operator==(const CloudSaveReplayRecord &) const noexcept = default;
    };

    /** @brief Attempt identity for matching asynchronous outcomes, including after process recovery. */
    struct CloudSaveReplayAttempt final {
        CloudSaveDurableMutation mutation;
        std::uint8_t number{};
    };

    /** @brief Exact request and durable deletion attempt. The caller cannot substitute another mutation or retry. */
    class CloudSaveDeletionDispatch final {
    public:
        /** @brief Returns the issued request for cancellation and owned observation. */
        [[nodiscard]] const CloudSaveRequest<PlatformServices::CloudMutationResult> &Request() const noexcept {
            return request_;
        }

    private:
        friend class CloudSaveReplayQueue;

        CloudSaveDeletionDispatch(CloudSaveReplayAttempt attempt, CloudSaveRequest<PlatformServices::CloudMutationResult> request)
            : attempt_(std::move(attempt)), request_(std::move(request)) {}

        CloudSaveReplayAttempt attempt_;
        CloudSaveRequest<PlatformServices::CloudMutationResult> request_;
    };

    /** @brief Single-owner Save queue, serialized on the coordinator storage lane.
     * @details Holds a per-partition exclusive lease. The host protects the root against replacement and keeps
     * the journal, transport and filesystem alive. Shutdown joins accepted work before releasing the queue.
     * Neither a provider handle nor a second copy of an archive is stored in this index.
     */
    class CloudSaveReplayQueue final {
    public:
        /** @brief Opens the current partition and checks its complete index.
         * @param files Host storage authority. @param root Private absolute normalized Save queue directory.
         * @param journal Exact Save binding. @param capacity Maximum active and retained terminal records, at most 1024.
         * @return Exclusive queue owner or a typed lease, integrity, or storage failure.
         */
        [[nodiscard]] static Result<CloudSaveReplayQueue> Open(DurableFileSystem &files, const std::filesystem::path &root,
                                                               const CloudSaveMutationJournal &journal, std::size_t capacity);

        /** @brief Returns a borrowed view invalidated by the next successful mutation. */
        [[nodiscard]] std::span<const CloudSaveReplayRecord> Records() const noexcept {
            return records_;
        }

        /** @brief Durably records a local upload or explicit retained deletion without contacting a provider.
         * @param lifecycle Local generation authority. @param access Current profile selection.
         * @param intent Exact immutable journal intent. @param now Current trusted time. @param expires Exclusive expiry time.
         * @param maximumAttempts Total attempts, between 1 and 16. @param cancellation Stop before index publication.
         * @return Current schedule. Repeating an existing ID never resets attempts or extends its expiry.
         */
        [[nodiscard]] Result<CloudSaveReplayRecord> Enqueue(Runtime::SaveSlotLifecycle &lifecycle,
                                                            const Runtime::SaveNamespaceAccessRequest &access,
                                                            CloudSaveMutationIntent intent, std::uint64_t now, std::uint64_t expires,
                                                            std::uint8_t maximumAttempts, const CancellationToken &cancellation = {});

        /** @brief Durably enters reconciliation before returning a live, revalidated mutation.
         * @param lifecycle Local generation authority. @param access Current profile binding. @param mutation Selected queue ID.
         * @param now Trusted time. @param cancellation Stop before publication.
         * @return Attempt or typed rejection. Use ProbeUpload/ReconcileUpload before upload and DispatchDeletion for deletes.
         * Interrupted attempts remain Reconciling. Reload their journal proof and resolve the exact outcome before another Begin.
         */
        [[nodiscard]] Result<CloudSaveReplayAttempt> Begin(Runtime::SaveSlotLifecycle &lifecycle,
                                                           const Runtime::SaveNamespaceAccessRequest &access,
                                                           Runtime::SaveCloudMutationId mutation, std::uint64_t now,
                                                           const CancellationToken &cancellation = {});

        /** @brief Acknowledges the exact durable upload evidence left by PublishUploadConfirmation or ReconcileUpload.
         * @param lifecycle Current local catalog authority. @param access Active profile lease.
         * @param attempt Exact persisted attempt. @param now Current trusted time.
         * @return Confirmed schedule or typed failure. May be retried after interruption without resending the upload.
         */
        [[nodiscard]] Result<CloudSaveReplayRecord> ConfirmUpload(Runtime::SaveSlotLifecycle &lifecycle,
                                                                  const Runtime::SaveNamespaceAccessRequest &access,
                                                                  const CloudSaveReplayAttempt &attempt, std::uint64_t now);

        /** @brief Rechecks a pending tombstone against retained local data immediately before conditional dispatch.
         * @param lifecycle Current local authority. @param access Active profile lease.
         * @param attempt Exact persisted attempt. @param now Current trusted time. @param operation Owning operation.
         * @return Bound provider request or typed failure. Recovery only retries the same immutable revision and mutation ID.
         */
        [[nodiscard]] Result<CloudSaveDeletionDispatch> DispatchDeletion(Runtime::SaveSlotLifecycle &lifecycle,
                                                                         const Runtime::SaveNamespaceAccessRequest &access,
                                                                         const CloudSaveReplayAttempt &attempt, std::uint64_t now,
                                                                         OperationId operation) const;

        /** @brief Durably acknowledges only a verified successful provider deletion, even on duplicate delivery.
         * @param access Active binding. @param dispatch Exact issued deletion.
         * @param completion Terminal provider observation. @param now Current trusted time.
         * @return Durable tombstone or typed failure. Never deletes or edits a restored local slot.
         */
        [[nodiscard]] Result<CloudSaveReplayRecord> ConfirmDeletion(
            const Runtime::SaveNamespaceAccessRequest &access, const CloudSaveDeletionDispatch &dispatch,
            const PlatformServices::PlatformRequestSnapshot<PlatformServices::CloudMutationResult> &completion, std::uint64_t now);

        /** @brief Records an exact attempt result. Only a proven non-commit permits a delayed retry.
         * @details Confirmed is rejected. Successful attempts require ConfirmUpload or ConfirmDeletion with durable evidence.
         * @param access Live profile binding. @param attempt Exact journal proof and persisted attempt number.
         * @param now Trusted observation time. @param outcome Verified disposition, Unknown for any unresolved remote effect.
         * @return Updated schedule or stale/storage failure. An unknown effect survives ordinary expiry.
         */
        [[nodiscard]] Result<CloudSaveReplayRecord> Resolve(const Runtime::SaveNamespaceAccessRequest &access,
                                                            const CloudSaveReplayAttempt &attempt, std::uint64_t now,
                                                            CloudSaveReplayOutcome outcome);

        /** @brief Reclaims a terminal schedule after the coordinator durably checkpoints its disposition.
         * @param now Trusted time. Confirmed deletions are retained until their original expiry.
         * @param record Exact terminal schedule. @return Success or stale/storage failure. Never retires pending or uncertain work.
         */
        [[nodiscard]] Result<void> Retire(CloudSaveReplayRecord record, std::uint64_t now = 0);

    private:
        CloudSaveReplayQueue(DurableFileSystem &files, std::filesystem::path path, const CloudSaveMutationJournal &journal,
                             std::size_t capacity, ExclusiveFileLock lease);
        /** @brief Replaces the entire schedule atomically, retaining no dispatch authority on uncertain publication. */
        [[nodiscard]] Result<void> Publish(std::vector<CloudSaveReplayRecord> next, const CancellationToken &cancellation = {});
        /** @brief Idempotently commits a checked attempt after its exact upload or deletion has been verified. */
        [[nodiscard]] Result<CloudSaveReplayRecord> PublishConfirmed(std::size_t index);
        /** @brief Matches the live queue, session and journal before dispatch or result publication. */
        [[nodiscard]] Result<std::size_t> CheckAttempt(const Runtime::SaveNamespaceAccessRequest &access,
                                                       const CloudSaveReplayAttempt &attempt, std::uint64_t now, bool allowConfirmed) const;
        /** @brief Revalidates exact selected generations, including explicitly retained soft deletes. */
        [[nodiscard]] Result<void> CheckSelection(Runtime::SaveSlotLifecycle &lifecycle, const Runtime::SaveNamespaceAccessRequest &access,
                                                  const CloudSaveMutationIntent &intent, const CancellationToken &cancellation) const;

        DurableFileSystem *files_;
        std::filesystem::path path_;
        const CloudSaveMutationJournal *journal_;
        std::size_t capacity_;
        ExclusiveFileLock lease_;
        std::vector<CloudSaveReplayRecord> records_;
        bool uncertain_{};
    };
}  // namespace Horo::Application
