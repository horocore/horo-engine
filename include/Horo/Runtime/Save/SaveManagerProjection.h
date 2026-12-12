#pragma once

/**
 * @file SaveManagerProjection.h
 * @brief Immutable, bounded save-manager presentation and stale-command contracts.
 */

#include "Horo/Foundation/Result.h"
#include "Horo/Runtime/Save/SaveNamespace.h"
#include "Horo/Runtime/Save/SaveOperationSnapshot.h"
#include "Horo/Runtime/Save/SaveSlotIndex.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Horo::Runtime {
    /** @brief Product-policy compatibility classification; never a codec decision. */
    enum class SaveManagerCompatibility : std::uint8_t {
        Unknown,
        Direct,
        MigrationAvailable,
        UnsupportedNewer,
        Unsupported
    };
    /** @brief Last trusted verification result, not a request to read an archive on the UI thread. */
    enum class SaveManagerIntegrity : std::uint8_t {
        Unknown,
        Verified,
        VerificationRequired,
        Failed
    };
    /** @brief Safe diagnostic category without paths, provider identifiers, or untrusted payload. */
    enum class SaveManagerDiagnosticKind : std::uint8_t {
        Storage,
        Corrupt,
        Incompatible,
        Conflict,
        Quota,
        Cancelled,
        Unknown,
    };

    /** @brief Opaque host-provided profile summary; account details remain with the profile owner. */
    struct SaveManagerProfileSource final {
        SaveNamespaceId namespaceId;
        bool available{};
    };

    /** @brief Detached assessment for one exact committed slot generation. */
    struct SaveManagerSlotAssessment final {
        SaveGameSlotId slot;
        SlotGenerationId generation;
        SaveManagerCompatibility compatibility{SaveManagerCompatibility::Unknown};
        SaveManagerIntegrity integrity{SaveManagerIntegrity::Unknown};
    };

    /** @brief Detached operation observation; terminal Error text is deliberately not projected. */
    struct SaveManagerOperationSource final {
        SaveOperationSnapshot snapshot;
        std::optional<SaveGameSlotId> slot;
        std::optional<SlotGenerationId> generation;
        std::optional<SaveManagerDiagnosticKind> failureCategory;
        std::optional<std::uint64_t> elapsedMilliseconds; /**< Host-measured monotonic elapsed time. Absent when unavailable. */
    };

    /** @brief Safe bounded diagnostic correlation, with no free-form message field. */
    struct SaveManagerDiagnostic final {
        SaveManagerDiagnosticKind kind{SaveManagerDiagnosticKind::Unknown};
        std::optional<SaveGameSlotId> slot;
        std::optional<SlotGenerationId> generation;
        std::optional<OperationId> operation;
    };

    /** @brief Qualified projection and query bounds, no larger than the catalog's qualified capacity. */
    struct SaveManagerProjectionLimits final {
        std::size_t maximumProfiles{64};
        std::size_t maximumSlots{4'096};
        std::size_t maximumOperations{64};
        std::size_t maximumDiagnostics{128};
        std::size_t maximumPageSize{128};
        std::size_t maximumFilterBytes{256};
    };

    /** @brief Borrowed input consumed synchronously and copied before Create returns. */
    struct SaveManagerProjectionInput final {
        const SaveNamespaceBindingSnapshot &binding;
        const SaveSlotIndex &catalog;
        std::uint64_t publicationRevision{}; /**< Host-incremented for every published projection change. */
        std::span<const SaveManagerProfileSource> profiles;
        std::span<const SaveManagerSlotAssessment> assessments;
        std::span<const SaveManagerOperationSource> operations;
        std::span<const SaveManagerDiagnostic> diagnostics;
    };

    /** @brief Complete identity of one immutable view publication. */
    struct SaveManagerSnapshotId final {
        SaveNamespaceId namespaceId;
        std::uint64_t bindingRevision{};
        std::uint64_t catalogRevision{};
        std::uint64_t publicationRevision{};
        [[nodiscard]] constexpr auto operator<=>(const SaveManagerSnapshotId &) const noexcept = default;
    };

    /** @brief Profile selection row detached from account/session implementations. */
    struct SaveManagerProfileRow final {
        SaveNamespaceId namespaceId;
        bool available{};
        bool active{};
    };

    /** @brief Stable slot row/detail value, detached from archive and storage objects. */
    struct SaveManagerSlotRow final {
        SaveGameSlotId slot;
        SlotGenerationId generation;
        SaveSlotKind kind{SaveSlotKind::Manual};
        SaveSlotCloudState cloud{SaveSlotCloudState::LocalOnly};
        SaveManagerCompatibility compatibility{SaveManagerCompatibility::Unknown};
        SaveManagerIntegrity integrity{SaveManagerIntegrity::Unknown};
        std::uint64_t savedAtUnixMilliseconds{};
        std::uint64_t playTimeNanoseconds{};
        SaveBaseSceneId baseScene;
        SaveSchemaVersion saveSchema;
        ProductSaveCompatibilityVersion productCompatibility;
        std::optional<SaveCheckpointId> checkpoint;
        std::optional<SaveThumbnailId> thumbnail;
        std::string displayName;
        std::string summary;
    };

    /** @brief Cancellation availability at one exact operation revision, never a live capability. */
    enum class SaveManagerCancellation : std::uint8_t {
        Unavailable,
        Available,
        Requested,
        CommitLocked
    };

    /** @brief Progress-only operation row; raw Error and cancellation capabilities are excluded. */
    struct SaveManagerOperationRow final {
        OperationId operation{};
        SaveOperationKind kind{SaveOperationKind::Save};
        SaveOperationState state{SaveOperationState::Queued};
        SaveOperationStage stage{SaveOperationStage::Queued};
        SaveOperationProgress progress{};
        SaveOperationCommitOutcome commit{SaveOperationCommitOutcome::NotCommitted};
        std::optional<SaveGameSlotId> slot;
        std::optional<SlotGenerationId> generation;
        std::optional<SaveManagerDiagnosticKind> failureCategory;
        std::uint64_t revision{};
        std::optional<std::uint64_t> elapsedMilliseconds;
        SaveManagerCancellation cancellation{SaveManagerCancellation::Unavailable};
        SaveCancellationReason cancellationReason{SaveCancellationReason::None};
    };

    /** @brief Detached cancellation intent bound to a specific publication and producer revision. */
    struct SaveManagerCancelIntent final {
        SaveManagerSnapshotId expectedSnapshot;
        OperationId operation{};
        std::uint64_t expectedRevision{};
        SaveOperationKind kind{SaveOperationKind::Save};
        std::optional<SaveGameSlotId> slot;
        std::optional<SlotGenerationId> generation;

        [[nodiscard]] bool operator==(const SaveManagerCancelIntent &) const noexcept = default;
    };

    /** @brief Presentation hint selected by severity and need for an explicit user decision. */
    enum class SaveManagerFeedbackSurface : std::uint8_t {
        Notification,
        Snackbar,
        Modal
    };

    /** @brief Closed message identities for host localization. Never use provider text as a message or key. */
    enum class SaveManagerFeedbackMessage : std::uint8_t {
        Completed,
        Cancelled,
        DeadlineExceeded,
        CheckStorage,
        CheckBackup,
        CheckCompatibility,
        ResolveConflict,
        FreeSpace,
        VerifyPublication,
        ReviewDiagnostics
    };

    /** @brief One detached terminal notice retaining safe operation and target context for localization. */
    struct SaveManagerCompletion final {
        SaveManagerOperationRow row;
        SaveManagerFeedbackSurface surface{SaveManagerFeedbackSurface::Notification};
        SaveManagerFeedbackMessage message{SaveManagerFeedbackMessage::ReviewDiagnostics};
    };

    /** @brief Detached selection follows a slot across refreshes but never authorizes an operation. */
    struct SaveManagerSelection final {
        SaveManagerSnapshotId snapshot;
        SaveGameSlotId slot;
        SlotGenerationId generation;
    };

    /** @brief Fresh details and an explicit signal when an overwrite changed the selected generation. */
    struct SaveManagerSelectionResult final {
        SaveManagerSelection selection;
        SaveManagerSlotRow detail;
        bool generationChanged{};
    };

    /** @brief Sort by slot identity, timestamp, duration or exact UTF-8 bytes. Ties use ascending slot identity. */
    enum class SaveManagerSlotSort : std::uint8_t {
        Slot,
        SavedAt,
        PlayTime,
        DisplayName
    };

    /** @brief Ordering of the primary slot sort key. */
    enum class SaveManagerSortDirection : std::uint8_t {
        Ascending,
        Descending
    };

    /** @brief Bounded filter applied to the selected ordering. */
    struct SaveManagerSlotFilter final {
        std::optional<SaveSlotKind> kind;
        std::optional<SaveSlotCloudState> cloud;
        std::optional<SaveManagerCompatibility> compatibility;
        std::optional<SaveManagerIntegrity> integrity;
        std::string nameContains; /**< Exact UTF-8 byte substring; no locale-dependent folding. */
        [[nodiscard]] bool operator==(const SaveManagerSlotFilter &) const noexcept = default;
    };

    /** @brief Cursor bound to immutable publication, exact filter and ordering. */
    struct SaveManagerPageCursor final {
        SaveManagerSnapshotId snapshot;
        SaveManagerSlotFilter filter;
        std::size_t nextMatch{};
        SaveManagerSlotSort sort{SaveManagerSlotSort::Slot};
        SaveManagerSortDirection direction{SaveManagerSortDirection::Ascending};
    };

    /** @brief One bounded query, optionally continuing an exact prior filter/publication. */
    struct SaveManagerPageRequest final {
        SaveManagerSlotFilter filter;
        std::size_t maximumRows{50};
        std::optional<SaveManagerPageCursor> cursor;
        SaveManagerSlotSort sort{SaveManagerSlotSort::Slot};
        SaveManagerSortDirection direction{SaveManagerSortDirection::Ascending};
    };

    /** @brief Owned page safe to retain after the source or snapshot is released. */
    struct SaveManagerPage final {
        std::vector<SaveManagerSlotRow> rows;
        std::size_t totalMatches{};
        std::optional<SaveManagerPageCursor> next;
    };

    /** @brief Intent carried with exact namespace/catalog and generation preconditions. */
    enum class SaveManagerCommandKind : std::uint8_t {
        Load,
        Delete
    };

    struct SaveManagerCommand final {
        SaveManagerCommandKind kind{SaveManagerCommandKind::Load};
        SaveManagerSnapshotId expectedSnapshot;
        SaveGameSlotId slot;
        SlotGenerationId expectedGeneration;
    };

    /**
     * @brief Shared immutable view for editor, runtime UI, CLI, and headless test adapters.
     *
     * Create runs on a producer/worker, never by synchronously querying storage from a UI thread.
     * Copies of this object retain only const owned values; no live runtime, archive or provider is retained.
     */
    class SaveManagerProjection final {
    public:
        /** @brief Validates bounds and source identity, then deep-copies presentation values.
         * @param input Borrowed detached host observations.
         * @param limits Qualified finite bounds.
         * @return Owned immutable publication or a stable projection error.
         */
        [[nodiscard]] static Result<SaveManagerProjection> Create(const SaveManagerProjectionInput &input,
                                                                  const SaveManagerProjectionLimits &limits = {});

        /** @brief Returns the exact view publication identity. @return Snapshot identity. */
        [[nodiscard]] const SaveManagerSnapshotId &Id() const noexcept;
        /** @brief Returns owned immutable profile rows. @return Borrow valid while this projection lives. */
        [[nodiscard]] std::span<const SaveManagerProfileRow> Profiles() const noexcept;
        /** @brief Returns owned immutable active-operation rows. @return Borrow valid while this projection lives. */
        [[nodiscard]] std::span<const SaveManagerOperationRow> Operations() const noexcept;
        /** @brief Returns safe diagnostic categories. @return Borrow valid while this projection lives. */
        [[nodiscard]] std::span<const SaveManagerDiagnostic> Diagnostics() const noexcept;
        /** @brief Finds one exact slot row without I/O. @param slot Stable slot identity. @return Owned row or empty. */
        [[nodiscard]] std::optional<SaveManagerSlotRow> Detail(SaveGameSlotId slot) const;
        /** @brief Captures a selection by slot identity independently of page position.
         * @param slot Stable slot identity in this publication.
         * @return Detached selection or an invalid/missing identity error.
         */
        [[nodiscard]] Result<SaveManagerSelection> Select(SaveGameSlotId slot) const;
        /** @brief Refreshes selection within a single active profile binding without renewing command preconditions.
         * @param previous Selection captured in this or an earlier publication.
         * @return Current detail and generation change, or stale if the slot disappeared or the binding changed.
         */
        [[nodiscard]] Result<SaveManagerSelectionResult> RefreshSelection(const SaveManagerSelection &previous) const;
        /** @brief Filters, sorts and pages a bounded catalog without I/O.
         * @param request Exact filter, page bound and optional continuation cursor.
         * @return Owned page or invalid/limit/stale error.
         */
        [[nodiscard]] Result<SaveManagerPage> Page(const SaveManagerPageRequest &request) const;
        /** @brief Captures exact preconditions for a slot action.
         * @param kind Load or delete intent.
         * @param slot Stable selected slot identity.
         * @return Command or stale error when the slot is absent.
         */
        [[nodiscard]] Result<SaveManagerCommand> Command(SaveManagerCommandKind kind, SaveGameSlotId slot) const;
        /** @brief Revalidates a command against the latest published view before dispatch.
         * @param command Captured UI/CLI intent.
         * @return Success or stale/invalid error. The owning service must recheck under its mutation lease.
         */
        [[nodiscard]] Result<void> ValidateCommand(const SaveManagerCommand &command) const;

        /** @brief Capture a cancellable operation at this exact publication.
         * @param operation Selected identity. @return Detached intent or a stale/invalid projection error.
         */
        [[nodiscard]] Result<SaveManagerCancelIntent> CancelIntent(OperationId operation) const;
        /** @brief Reject stale requests or operations that no longer permit cancellation.
         * @param intent Previously captured intent. @return Success only against the same eligible revision.
         * The producer must still request cancellation atomically through the original operation owner.
         */
        [[nodiscard]] Result<void> ValidateCancelIntent(const SaveManagerCancelIntent &intent) const;

    private:
        struct Data;
        explicit SaveManagerProjection(std::shared_ptr<const Data> data) noexcept;
        std::shared_ptr<const Data> data_;
    };

    /** @brief One owner-thread observer per admitted operation, retained by the host across panel detach/reattach.
     * Holds only value identities. Destruction neither cancels work nor acknowledges the operation.
     */
    class SaveManagerCompletionObserver final {
    public:
        /** @brief Bind to an operation in an immutable publication. @param view Initial host publication.
         * @param operation Existing operation identity. A missing row leaves this observer invalid.
         */
        SaveManagerCompletionObserver(const SaveManagerProjection &view, OperationId operation) noexcept;
        SaveManagerCompletionObserver(const SaveManagerCompletionObserver &) = delete;
        SaveManagerCompletionObserver &operator=(const SaveManagerCompletionObserver &) = delete;

        /** @brief Consume the first terminal notice across all surfaces sharing this observer.
         * @param view Latest publication. @return No notice while pending or after delivery, or an identity/revision error.
         */
        [[nodiscard]] Result<std::optional<SaveManagerCompletion>> Take(const SaveManagerProjection &view);

    private:
        SaveManagerSnapshotId publication_;
        std::optional<SaveManagerOperationRow> observed_;
        bool delivered_{};
    };
}  // namespace Horo::Runtime
