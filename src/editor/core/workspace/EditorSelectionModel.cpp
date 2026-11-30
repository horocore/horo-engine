#include "editor/project_model/EditorSelectionModel.h"

#include "EditorSelectionModelErrors.h"

#include <algorithm>
#include <utility>

namespace Horo::Editor {
    using SceneSource::SceneObjectId;

    /** @copydoc EditorSelectionModel::Current */
    const SelectionSnapshot &EditorSelectionModel::Current() const noexcept {
        return current_;
    }

    /** @copydoc EditorSelectionModel::SetObjects */
    Result<void> EditorSelectionModel::SetObjects(const std::vector<SceneObjectId> &objects, const std::optional<SceneObjectId> primary) {
        std::vector<SceneObjectId> uniqueObjects;
        uniqueObjects.reserve(objects.size());
        for (const SceneObjectId object : objects) {
            if (!object.IsValid() || !contains_(source_, object)) {
                return Result<void>::Failure(
                    MakeError(SelectionErrors::ObjectNotFound, "Selected scene object does not exist in the active document."));
            }
            if (std::ranges::find(uniqueObjects, object) == uniqueObjects.end()) {
                uniqueObjects.push_back(object);
            }
        }
        if (primary.has_value() && std::ranges::find(uniqueObjects, *primary) == uniqueObjects.end()) {
            return Result<void>::Failure(
                MakeError(SelectionErrors::InvalidPrimary, "Primary scene object must be part of the selected object set."));
        }
        if (uniqueObjects == current_.objects && primary == current_.primary) {
            return Result<void>::Success();
        }

        current_.objects = std::move(uniqueObjects);
        current_.primary = primary;
        Publish(current_.objects.empty() ? SelectionChangeKind::Cleared : SelectionChangeKind::ObjectsChanged);
        return Result<void>::Success();
    }

    /** @copydoc EditorSelectionModel::Reconcile */
    void EditorSelectionModel::Reconcile() {
        const std::size_t previousSize = current_.objects.size();
        std::erase_if(current_.objects, [this](const SceneObjectId object) {
            return !contains_(source_, object);
        });
        const bool primaryRemoved = current_.primary.has_value() && !contains_(source_, *current_.primary);
        if (primaryRemoved) {
            current_.primary = current_.objects.empty() ? std::nullopt : std::optional<SceneObjectId>{current_.objects.front()};
        }
        if (current_.objects.size() != previousSize || primaryRemoved) {
            Publish(current_.objects.empty() ? SelectionChangeKind::Cleared : SelectionChangeKind::Reconciled);
        }
    }

    /** @copydoc EditorSelectionModel::Clear */
    void EditorSelectionModel::Clear() {
        if (ClearForTransaction())
            NotifyTransactionClear();
    }

    /** @copydoc EditorSelectionModel::ClearForTransaction */
    bool EditorSelectionModel::ClearForTransaction() noexcept {
        if (current_.objects.empty() && !current_.primary)
            return false;
        current_.objects.clear();
        current_.primary.reset();
        ++current_.revision.value;
        return true;
    }

    /** @copydoc EditorSelectionModel::NotifyTransactionClear */
    void EditorSelectionModel::NotifyTransactionClear() {
        events_->Publish(SelectionChangedEvent{current_.revision, SelectionChangeKind::Cleared});
    }

    /** @copydoc EditorSelectionModel::Publish */
    void EditorSelectionModel::Publish(const SelectionChangeKind kind) {
        ++current_.revision.value;
        events_->Publish(SelectionChangedEvent{current_.revision, kind});
    }
}  // namespace Horo::Editor
