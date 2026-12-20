#include "UiFocusGraphInternal.h"

#include <algorithm>
#include <span>

namespace Horo::Runtime::Ui {
    namespace {
        /** @brief Checks the saved path's shape without requiring its identities to survive a reload. */
        [[nodiscard]] bool HasValidPath(const UiFocusRestoration &path) noexcept {
            if (!path.focused.IsValid())
                return path.ancestorCount == 0;
            // The focused node itself occupies one level of the bounded parent chain.
            if (path.ancestorCount >= MaximumUiFocusGraphDepth)
                return false;
            const auto ancestors = std::span{path.ancestors}.first(path.ancestorCount);
            for (auto it = ancestors.begin(); it != ancestors.end(); ++it) {
                if (!it->IsValid() || *it == path.focused || std::find(ancestors.begin(), it, *it) != it)
                    return false;
            }
            return true;
        }
    }  // namespace

    /** @copydoc UiFocusGraph::CaptureRestoration */
    Result<UiFocusRestoration> UiFocusGraph::CaptureRestoration() const {
        if (!storage_ || storage_->lifecycle != UiFocusGraphState::Active)
            return FocusGraphDetail::Failure<UiFocusRestoration>(UiErrors::FocusLifecycleUnavailable);
        Storage::RestorationEntry path;
        storage_->CollectPath(storage_->focusedIndex, path);
        return Result<UiFocusRestoration>::Success({storage_->descriptor.owner, path.focused, path.ancestors, path.ancestorCount});
    }

    /** @copydoc UiFocusGraph::Restore */
    Result<UiFocusChange> UiFocusGraph::Restore(const UiFocusRestoration &restoration) {
        if (!storage_ || storage_->lifecycle != UiFocusGraphState::Active)
            return FocusGraphDetail::Failure<UiFocusChange>(UiErrors::FocusLifecycleUnavailable);
        const auto &current = storage_->descriptor.owner;
        if (!restoration.source.IsValid() || !HasValidPath(restoration))
            return FocusGraphDetail::Failure<UiFocusChange>(UiErrors::FocusInvalid);
        if (!FocusGraphDetail::SameStaticScope(restoration.source, current))
            return FocusGraphDetail::Failure<UiFocusChange>(UiErrors::FocusScopeMismatch);
        if (restoration.source.documentRevision > current.documentRevision || restoration.source.treeRevision > current.treeRevision ||
            restoration.source.interaction > current.interaction)
            return FocusGraphDetail::Failure<UiFocusChange>(UiErrors::FocusSourceStale);
        const auto previous = storage_->CurrentTarget();
        const Storage::RestorationEntry path{restoration.focused, restoration.ancestors, restoration.ancestorCount};
        storage_->focusedIndex = storage_->ResolveRestoration(path);
        return Result<UiFocusChange>::Success(storage_->BuildChange(previous, UiFocusChangeReason::ModalClosed));
    }
}  // namespace Horo::Runtime::Ui
