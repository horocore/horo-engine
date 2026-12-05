#pragma once

/** @file SourceDocumentSnapshot.h @brief Immutable source snapshots and UTF-8 text metadata. */

#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Editor/SourceDocumentPublicationFence.h"

#include <compare>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace Horo::Editor {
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
        /** @brief Captures this root's identity for use by a deferred command.
         * @return A weak publication fence, empty for an inert snapshot.
         */
        [[nodiscard]] SourceDocumentPublicationFence PublicationFence() const noexcept;
        /** @brief Checks whether the fence identifies this exact immutable root.
         * @param fence Previously captured publication identity.
         * @return True for the same nonempty root. Call IsCurrent() to check whether the owner still publishes it.
         */
        [[nodiscard]] bool MatchesPublicationFence(const SourceDocumentPublicationFence &fence) const noexcept;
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
        /** @brief Checks whether the immediate durable in-place save of this publication is still current.
         * @return False for an unsaved publication, a later edit or save, or a retired owner.
         */
        [[nodiscard]] bool IsCurrentInPlaceSave() const noexcept;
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
}  // namespace Horo::Editor
