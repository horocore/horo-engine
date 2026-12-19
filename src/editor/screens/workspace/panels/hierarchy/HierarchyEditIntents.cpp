#include "Horo/Runtime/InputPresentation.h"
#include "editor/core/document/SceneDocumentValidation.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyProjection.h"
#include "editor/screens/workspace/panels/hierarchy/HierarchyEditSession.h"

#include <algorithm>
#include <ranges>
#include <utility>

namespace Horo::Editor {
    using SceneSource::SceneObjectId;

    /** @copydoc HierarchyEditSession::CanPastePrefab */
    bool HierarchyEditSession::CanPastePrefab() const noexcept {
        return m_prefabProjection && m_prefabProjection->canPasteInstance;
    }

    /** @copydoc HierarchyEditSession::SelectCommand */
    HierarchyEditIntent HierarchyEditSession::SelectCommand(const HierarchyNodeId id, const HierarchySelectionGesture gesture) {
        if (PrefabTarget(id) != nullptr)
            return PrefabCommand(id, PrefabHierarchyAction::Select);
        std::vector<SceneObjectId> selected;
        const SceneObjectId clicked{id};
        if (gesture == HierarchySelectionGesture::Toggle) {
            selected = m_selectedObjects;
            if (const auto existing = std::ranges::find(selected, clicked); existing == selected.end()) {
                selected.push_back(clicked);
            } else {
                selected.erase(existing);
            }
            m_selectionAnchor = id;
        } else if (gesture == HierarchySelectionGesture::Range && m_selectionAnchor.has_value()) {
            selected = RangeSelection(id);
        }
        if (selected.empty() && gesture != HierarchySelectionGesture::Toggle) {
            selected.push_back(clicked);
            m_selectionAnchor = id;
        }

        std::optional<SceneObjectId> primary;
        if (std::ranges::find(selected, clicked) != selected.end()) {
            primary = clicked;
        } else if (!selected.empty()) {
            primary = selected.back();
        }

        return HierarchySelectionIntent{HierarchySelectionIntent::Action::Select, std::move(selected), primary};
    }

    /** @copydoc HierarchyEditSession::CreateCommand */
    HierarchyEditIntent HierarchyEditSession::CreateCommand(const Runtime::PrimitiveId primitive,
                                                            const std::optional<SceneObjectId> parent) {
        return HierarchyPrimitiveIntent{primitive, parent};
    }

    /** @copydoc HierarchyEditSession::DuplicateCommand */
    HierarchyEditIntent HierarchyEditSession::DuplicateCommand(const HierarchyNodeId id) {
        return HierarchyDuplicateIntent{SceneObjectId{id}};
    }

    /** @copydoc HierarchyEditSession::RenameCommand */
    HierarchyEditIntent HierarchyEditSession::RenameCommand(const HierarchyNodeId id, const std::string_view name) {
        if (!IsValidSceneObjectName(name))
            return {};
        return HierarchyRenameIntent{SceneObjectId{id}, std::string{name}};
    }

    /** @copydoc HierarchyEditSession::ToggleVisibilityCommand */
    HierarchyEditIntent HierarchyEditSession::ToggleVisibilityCommand(const HierarchyNode &node) {
        return HierarchyEditorStateIntent{SceneObjectId{node.id}, {.visible = !node.locallyVisible, .locked = node.locallyLocked}};
    }

    /** @copydoc HierarchyEditSession::ToggleLockCommand */
    HierarchyEditIntent HierarchyEditSession::ToggleLockCommand(const HierarchyNode &node) {
        return HierarchyEditorStateIntent{SceneObjectId{node.id}, {.visible = node.locallyVisible, .locked = !node.locallyLocked}};
    }

    /** @copydoc HierarchyEditSession::DeleteSelectionCommand */
    HierarchyEditIntent HierarchyEditSession::DeleteSelectionCommand() const {
        const auto primary = SelectedId();
        if (primary && PrefabTarget(*primary) != nullptr)
            return PrefabCommand(*primary, PrefabHierarchyAction::DeleteInstance);
        if (m_selectedObjects.empty())
            return {};
        return HierarchySelectionIntent{HierarchySelectionIntent::Action::Delete, m_selectedObjects,
                                        primary ? std::optional{SceneObjectId{*primary}} : std::nullopt};
    }

    /** @copydoc HierarchyEditSession::IsDeleteShortcut */
    bool HierarchyEditSession::IsDeleteShortcut(const Input::Key key, const Input::ModifierState &modifiers) noexcept {
        return key == Input::Key::Delete || (key == Input::Key::Backspace && (modifiers.shift || modifiers.command));
    }

    /** @copydoc HierarchyEditSession::PrefabCommand */
    HierarchyEditIntent HierarchyEditSession::PrefabCommand(const HierarchyNodeId id, const PrefabHierarchyAction action) const {
        const auto *target = PrefabTarget(id);
        if (target == nullptr || !m_prefabProjection)
            return {};
        return PrefabHierarchyCommand{m_prefabProjection->documentSession, m_prefabProjection->publication,
                                      m_prefabProjection->documentRevision, *target, action};
    }
}  // namespace Horo::Editor
