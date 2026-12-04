#include "Horo/Editor/SourceEditBatch.h"

#include <utility>

namespace Horo::Editor {
    struct SourceEditBatch::Data final {
        std::vector<SourceBatchItem> items;
        bool undoable{};
    };

    /** @copydoc SourceEditBatch::SourceEditBatch(std::vector<SourceBatchItem>,bool) */
    SourceEditBatch::SourceEditBatch(std::vector<SourceBatchItem> items, const bool undoable)
        : data_(std::make_shared<Data>(Data{std::move(items), undoable})) {}

    /** @copydoc SourceEditBatch::Items */
    std::span<const SourceBatchItem> SourceEditBatch::Items() const noexcept {
        return data_ ? std::span<const SourceBatchItem>{data_->items} : std::span<const SourceBatchItem>{};
    }

    /** @copydoc SourceEditBatch::CanUndo */
    bool SourceEditBatch::CanUndo() const noexcept {
        return data_ && data_->undoable;
    }
}  // namespace Horo::Editor
