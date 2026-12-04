#pragma once

/** @file SourceEditBatch.h @brief Receipts for atomic source edits and reviewed file transactions. */

#include "Horo/Editor/SourceDocumentSnapshot.h"

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace Horo::Editor {
    /** @brief One document result in request order, including unchanged documents. */
    struct SourceBatchItem final {
        SourceDocumentSnapshot snapshot;
        bool changed{};
    };

    /** @brief An owner-issued receipt for one atomic buffer transaction. */
    class SourceEditBatch final {
    public:
        /** @brief Creates an inert receipt. */
        SourceEditBatch() = default;

        /** @brief Reads the outcome for each requested document. */
        [[nodiscard]] std::span<const SourceBatchItem> Items() const noexcept;

        /** @brief Reports whether each changed document retained its undo entry at publication. */
        [[nodiscard]] bool CanUndo() const noexcept;

        /** @brief Checks exact nonempty receipt identity. @param other Receipt to compare.
         * @return True if both receipts refer to the same owner publication.
         */
        [[nodiscard]] bool SharesStateWith(const SourceEditBatch &other) const noexcept {
            return data_ && data_ == other.data_;
        }

    private:
        friend class SourceDocumentService;

        /** @brief Freezes the staged outcomes before the owner commits the transaction.
         * @param items Outcomes in request order. @param undoable Whether all changed documents can undo the edit.
         */
        SourceEditBatch(std::vector<SourceBatchItem> items, bool undoable);

        struct Data;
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
}  // namespace Horo::Editor
