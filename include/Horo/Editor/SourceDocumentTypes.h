#pragma once

/** @file SourceDocumentTypes.h @brief Immutable source snapshots and revision-bound edit and save values. */

#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/Result.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Horo::Editor {
    namespace SourceDocumentErrors {
        extern const ErrorCodeDescriptor Invalid;
        extern const ErrorCodeDescriptor TooLarge;
        extern const ErrorCodeDescriptor Binary;
        extern const ErrorCodeDescriptor Encoding;
        extern const ErrorCodeDescriptor Removed;
        extern const ErrorCodeDescriptor ReadFailed;
        extern const ErrorCodeDescriptor DiskChanged;
        extern const ErrorCodeDescriptor Stale;
        extern const ErrorCodeDescriptor Closed;
        extern const ErrorCodeDescriptor WrongThread;
        extern const ErrorCodeDescriptor Cancelled;
        extern const ErrorCodeDescriptor SaveConflict;
        extern const ErrorCodeDescriptor SaveOutcomeUnknown;
        extern const ErrorCodeDescriptor Busy;
    }  // namespace SourceDocumentErrors

    /** @brief Exact newline families present in a UTF-8 byte sequence; no normalization occurs. */
    enum class SourceNewlines : std::uint8_t {
        None,
        Lf,
        CrLf,
        Cr,
        Mixed
    };
    /** @brief Last explicit disk inspection; errors preserve both current buffer and original base. */
    enum class SourceExternalState : std::uint8_t {
        InSync,
        Changed,
        Removed,
        Unreadable
    };

    /** @brief Validated encoding metadata; UTF-16/32 and malformed UTF-8 are rejected. */
    struct SourceTextMetadata final {
        bool utf8Bom{}; /**< A leading UTF-8 BOM is retained in the owned bytes. */
        SourceNewlines newlines{SourceNewlines::None};
        auto operator<=>(const SourceTextMetadata &) const = default;
    };

    /** @brief Finite owner reservations. Detached readers retain their own snapshot leases. */
    struct SourceDocumentLimits final {
        std::size_t maximumDocumentBytes{8 * 1024 * 1024};
        std::size_t maximumResidentBytes{64 * 1024 * 1024}; /**< Owner text/base bytes, including replacement overlap. */
        std::size_t maximumDocuments{64};
        std::size_t maximumHistoryBytes{2 * 1024 * 1024}; /**< Per document; oversized edits clear history. */
        std::size_t maximumHistoryEntries{256};
    };

    namespace Detail {
        struct SourceDocumentRoot;
    }

    /** @brief Owned immutable read lease, safe on any thread after synchronized handoff.
     * @details Views remain valid while this snapshot (or a copy) lives. Neither edits, reload,
     * close, widget destruction nor service destruction change its bytes or metadata.
     * A moved-from/default snapshot is inert; it has revision zero and empty text.
     */
    class SourceDocumentSnapshot final {
    public:
        SourceDocumentSnapshot() = default;
        /** @brief Returns exact session identity. @return Empty identity for an inert snapshot. */
        [[nodiscard]] DocumentIdentity Identity() const;
        /** @brief Checks exact immutable published-root identity without copying paths or comparing source bytes.
         * @param other Retained publication to compare. @return True for the same root, including two inert snapshots.
         * @details This is not semantic text equality. Both leases retain their roots throughout comparison, preventing
         *          address reuse from identifying another publication as the same root. */
        [[nodiscard]] bool SharesStateWith(const SourceDocumentSnapshot &other) const noexcept;
        /** @brief Observe whether the source owner still publishes this exact revision.
         * @return False for an inert snapshot, a newer publication, or a retired owner.
         * @details The witness can be read from a worker without calling the owner-only document service.
         * A stale snapshot remains an immutable byte lease.
         */
        [[nodiscard]] bool IsCurrent() const noexcept;
        /** @brief Observes whether this exact revision was durably saved to its original source identity.
         * @return True after an in-place durable save started from this revision.
         * @details The owner marks the receipt once. Detached snapshots retain it after later edits or close.
         */
        [[nodiscard]] bool WasSavedInPlace() const noexcept;
        /** @brief Returns the monotonic committed observation/edit revision. @return Zero when inert. */
        [[nodiscard]] std::uint64_t Revision() const noexcept;
        /** @brief Returns the revision of the last explicitly loaded or durably saved disk base. @return Zero when inert. */
        [[nodiscard]] std::uint64_t BaseRevision() const noexcept;
        /** @brief Returns exact validated current bytes. @return Read-only call-independent borrowed view. */
        [[nodiscard]] std::string_view Text() const noexcept;
        /** @brief Share the exact immutable text with a bounded consumer without copying the document. */
        [[nodiscard]] std::shared_ptr<const std::string> TextLease() const noexcept;
        /** @brief Returns exact last explicitly loaded or durably saved disk bytes. @return Read-only base view. */
        [[nodiscard]] std::string_view DiskBase() const noexcept;
        /** @brief Compares current authored bytes to the saved base, not notification revisions. @return False when equal and durability is
         * confirmed, or inert. */
        [[nodiscard]] bool Dirty() const noexcept;
        /** @brief Returns current encoding/newline evidence. @return Default metadata when inert. */
        [[nodiscard]] SourceTextMetadata Metadata() const noexcept;
        /** @brief Returns saved-base encoding/newline evidence. @return Default metadata when inert. */
        [[nodiscard]] SourceTextMetadata BaseMetadata() const noexcept;
        /** @brief Returns last explicit disk inspection disposition. @return Unreadable when inert. */
        [[nodiscard]] SourceExternalState ExternalState() const noexcept;

    private:
        friend class SourceDocumentService;
        explicit SourceDocumentSnapshot(std::shared_ptr<const Detail::SourceDocumentRoot> root) noexcept;
        std::shared_ptr<const Detail::SourceDocumentRoot> root_;
    };

    /** @brief Nonempty half-open byte selection in one exact source document revision. */
    struct SourceContextRange final {
        std::size_t offset{};
        std::size_t length{};
        auto operator<=>(const SourceContextRange &) const = default;
    };

    /** @brief Host-issued editor-view identity, scoped to a project session; zero denotes a non-view edit. */
    struct SourceEditingViewId final {
        std::uint64_t value{};
        auto operator<=>(const SourceEditingViewId &) const = default;
    };

    /** @brief View-local caret/anchor byte offsets and logical scroll position captured around a semantic edit. */
    struct SourceEditingView final {
        std::size_t anchor{};
        std::size_t caret{};
        float scrollLines{};
        SourceEditingViewId viewId{}; /**< History metadata only; never a canonical document selection. */
        auto operator<=>(const SourceEditingView &) const = default;
    };

    /** @brief Why history cannot reach an earlier document state; the host presents this limitation. */
    enum class SourceHistoryBoundary {
        None,
        Evicted,
        OversizedEdit
    };

    /** @brief Bounded history availability for one exact admitted document. */
    struct SourceHistoryState final {
        std::size_t undoEntries{};
        std::size_t redoEntries{};
        std::size_t retainedBytes{};
        SourceHistoryBoundary boundary{SourceHistoryBoundary::None};
    };

    /** @brief Revision-fenced semantic byte-range edit; offsets may not split a UTF-8 scalar or BOM. */
    struct SourceTextEdit final {
        std::uint64_t expectedRevision{};
        std::size_t offset{};
        std::size_t eraseBytes{};
        std::string_view insert; /**< Synchronously borrowed, copied before publication; never retained. */
        std::optional<SourceEditingView> beforeView{};
        std::optional<SourceEditingView> afterView{};
    };

    /** @brief One document result in request order, including unchanged documents. */
    struct SourceBatchItem final {
        SourceDocumentSnapshot snapshot;
        bool changed{};
    };

    /** @brief An owner-issued receipt for one atomic buffer transaction. */
    class SourceEditBatch final {
    public:
        /** @brief Reads the outcome for each requested document. */
        [[nodiscard]] std::span<const SourceBatchItem> Items() const noexcept {
            return data_ ? std::span<const SourceBatchItem>{data_->items} : std::span<const SourceBatchItem>{};
        }

        /** @brief Reports whether each changed document retained its undo entry at publication. */
        [[nodiscard]] bool CanUndo() const noexcept {
            return data_ && data_->undoable;
        }

        /** @brief Checks exact nonempty receipt identity. @param other Receipt to compare.
         * @return True if both receipts refer to the same owner publication.
         */
        [[nodiscard]] bool SharesStateWith(const SourceEditBatch &other) const noexcept {
            return data_ && data_ == other.data_;
        }

    private:
        friend class SourceDocumentService;

        struct Data final {
            std::vector<SourceBatchItem> items;
            bool undoable{};
        };

        std::shared_ptr<const Data> data_;
    };

    /** @brief Receipt for edits, unsaved creations and renamed sources published together. */
    struct SourceFileReviewBatch final {
        SourceEditBatch edits;
        std::vector<SourceDocumentSnapshot> drafts;
        std::vector<SourceDocumentSnapshot> renames;
        std::vector<SourceDocumentSnapshot> renamedFrom;
        std::size_t deletions{};
    };

    /** @brief Revision-fenced save intent; explicit overwrite consent is tied to exact observed disk bytes. */
    struct SourceSaveRequest final {
        DocumentInstanceId instance;
        std::uint64_t expectedRevision{};
        std::optional<std::string> approvedDiskBytes; /**< Empty optional compares the original disk base. */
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
}  // namespace Horo::Editor
