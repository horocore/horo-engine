#pragma once

/**
 * @file EditorSelectionModel.h
 * @brief Editor-session authority for stable scene-object selection.
 */

#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Scene/SceneObjectId.h"

#include <concepts>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Horo::Editor {
    /** @brief Monotonic selection-state revision within one editor session. */
    struct SelectionRevision {
        std::uint64_t value{0};

        [[nodiscard]] constexpr auto operator<=>(const SelectionRevision &) const noexcept = default;
    };

    /** @brief Reason the authoritative selection changed. */
    enum class SelectionChangeKind : std::uint8_t {
        ObjectsChanged,
        Reconciled,
        Cleared,
    };

    /** @brief Immutable view of the current stable object selection. */
    struct SelectionSnapshot {
        SelectionRevision revision;
        std::vector<SceneSource::SceneObjectId> objects;
        std::optional<SceneSource::SceneObjectId> primary;
    };

    /** @brief Notification emitted after the selection authority commits a new state. */
    struct SelectionChangedEvent {
        static constexpr auto HoroEventTypeName = "SelectionChangedEvent";

        SelectionRevision revision;
        SelectionChangeKind kind{SelectionChangeKind::ObjectsChanged};
    };

    /** @brief Owns and validates editor-session scene-object selection. */
    class EditorSelectionModel final {
    public:
        /**
         * @brief Creates a selection authority with a read-only object membership query.
         * @tparam Source Owner of a const, non-throwing object membership query.
         * @param source Borrowed authoritative object owner that outlives this model.
         * @param events Borrowed editor-session notification bus that outlives this model.
         */
        template <typename Source>
            requires requires(const Source &source, SceneSource::SceneObjectId id) {
                { source.Contains(id) } noexcept -> std::same_as<bool>;
            }
        EditorSelectionModel(Source &source, EditorDataBus &events) noexcept
            : source_(std::addressof(source)), contains_([](const void *context, SceneSource::SceneObjectId id) noexcept {
                  return static_cast<const Source *>(context)->Contains(id);
              }),
              events_(&events) {}

        /** @brief Returns the current immutable selection snapshot. */
        [[nodiscard]] const SelectionSnapshot &Current() const noexcept;

        /**
         * @brief Atomically replaces selected scene objects after validating stable identities.
         * @param objects Selected object identities in stable presentation order.
         * @param primary Primary identity, which must also appear in @p objects.
         * @return Success, or a typed validation error without changing selection.
         */
        [[nodiscard]] Result<void> SetObjects(const std::vector<SceneSource::SceneObjectId> &objects,
                                              std::optional<SceneSource::SceneObjectId> primary);

        /** @brief Removes identities no longer present in the authoritative document. */
        void Reconcile();

        /** @brief Clears current selection; repeated calls are safe and do not republish. */
        void Clear();

        /** @brief Clears canonical selection and advances its revision without allocation or callbacks.
         * @return True when a post-commit clear notification is required.
         * @details Owner-thread transaction publication only; NotifyTransactionClear follows after all owners commit.
         */
        [[nodiscard]] bool ClearForTransaction() noexcept;
        /** @brief Emits the already committed clear invalidation; no selection state is changed. */
        void NotifyTransactionClear();

    private:
        /** @brief Advances the selection revision and emits one post-commit notification. */
        void Publish(SelectionChangeKind kind);

        const void *source_;
        bool (*contains_)(const void *, SceneSource::SceneObjectId) noexcept;
        EditorDataBus *events_;
        SelectionSnapshot current_{};
    };
}  // namespace Horo::Editor
