#include "Horo/Runtime/InputPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "Horo/Runtime/Scene/PrimitiveCatalog.h"
#include "editor/core/document/SceneDocumentValidation.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/panels/hierarchy/HierarchyEditSession.h"

#include <algorithm>
#include <ranges>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Carries one authored object identity into a workspace command. */
        [[nodiscard]] EditorWorkspaceViewCommandData MakeObjectCommand(const EditorWorkspaceViewCommand command, const HierarchyNodeId id) {
            EditorWorkspaceViewCommandData result;
            result.command = command;
            result.objectPayload = SceneObjectId{id};
            return result;
        }
    }  // namespace

    /** @copydoc HierarchyEditSession::Synchronize(const EditorWorkspaceViewModel &) */
    void HierarchyEditSession::Synchronize(const EditorWorkspaceViewModel &viewModel) {
        Synchronize(HierarchySessionView{
            .objects = viewModel.objects,
            .documentRevision = viewModel.documentRevision,
            .hierarchyRevealObject = viewModel.hierarchyRevealObject,
            .hierarchyRevealRevision = viewModel.hierarchyRevealRevision,
            .primarySelection = viewModel.primarySelection,
            .selectedObjects = viewModel.selectedObjects,
            .prefabHierarchy = viewModel.prefabHierarchy,
            .prefabSelection = viewModel.prefabSelection,
        });
    }

    /** @copydoc HierarchyEditSession::SelectCommand */
    EditorWorkspaceViewCommandData HierarchyEditSession::SelectCommand(const HierarchyNodeId id, const HierarchySelectionGesture gesture) {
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

        EditorWorkspaceViewCommandData result;
        result.command = EditorWorkspaceViewCommand::SelectObject;
        result.objectSelection = ObjectSelectionRequest{.objects = std::move(selected), .primary = primary};
        return result;
    }

    /** @copydoc HierarchyEditSession::CreateCommand */
    EditorWorkspaceViewCommandData HierarchyEditSession::CreateCommand(const Runtime::PrimitiveId primitive,
                                                                       const std::optional<SceneObjectId> parent) {
        EditorWorkspaceViewCommandData result;
        result.command = EditorWorkspaceViewCommand::CreatePrimitive;
        result.primitivePayload = primitive;
        result.objectPayload = parent;
        return result;
    }

    /** @copydoc HierarchyEditSession::DuplicateCommand */
    EditorWorkspaceViewCommandData HierarchyEditSession::DuplicateCommand(const HierarchyNodeId id) {
        return MakeObjectCommand(EditorWorkspaceViewCommand::DuplicateObject, id);
    }

    /** @copydoc HierarchyEditSession::RenameCommand */
    EditorWorkspaceViewCommandData HierarchyEditSession::RenameCommand(const HierarchyNodeId id, const std::string_view name) {
        if (!IsValidSceneObjectName(name))
            return {};

        EditorWorkspaceViewCommandData result = MakeObjectCommand(EditorWorkspaceViewCommand::UpdateObjectName, id);
        result.stringPayload = std::string{name};
        return result;
    }

    /** @copydoc HierarchyEditSession::ToggleVisibilityCommand */
    EditorWorkspaceViewCommandData HierarchyEditSession::ToggleVisibilityCommand(const HierarchyNode &node) {
        EditorWorkspaceViewCommandData result;
        result.command = EditorWorkspaceViewCommand::UpdateObjectEditorState;
        result.objectPayload = SceneObjectId{node.id};
        result.editorStatePayload = SceneObjectEditorState{.visible = !node.locallyVisible, .locked = node.locallyLocked};
        return result;
    }

    /** @copydoc HierarchyEditSession::ToggleLockCommand */
    EditorWorkspaceViewCommandData HierarchyEditSession::ToggleLockCommand(const HierarchyNode &node) {
        EditorWorkspaceViewCommandData result;
        result.command = EditorWorkspaceViewCommand::UpdateObjectEditorState;
        result.objectPayload = SceneObjectId{node.id};
        result.editorStatePayload = SceneObjectEditorState{.visible = node.locallyVisible, .locked = !node.locallyLocked};
        return result;
    }

    /** @copydoc HierarchyEditSession::DeleteSelectionCommand */
    EditorWorkspaceViewCommandData HierarchyEditSession::DeleteSelectionCommand() const {
        if (const auto selected = SelectedId(); selected && PrefabTarget(*selected) != nullptr)
            return PrefabCommand(*selected, PrefabHierarchyAction::DeleteInstance);
        if (m_selectedObjects.empty())
            return {};
        EditorWorkspaceViewCommandData result;
        result.command = EditorWorkspaceViewCommand::DeleteSelectedObjects;
        result.objectSelection = ObjectSelectionRequest{
            .objects = m_selectedObjects,
            .primary = SelectedId().has_value() ? std::optional<SceneObjectId>{SceneObjectId{*SelectedId()}} : std::nullopt,
        };
        return result;
    }

    /** @copydoc HierarchyEditSession::IsDeleteShortcut */
    bool HierarchyEditSession::IsDeleteShortcut(const Input::Key key, const Input::ModifierState &modifiers) noexcept {
        return key == Input::Key::Delete || (key == Input::Key::Backspace && (modifiers.shift || modifiers.command));
    }

    /** @copydoc HierarchyEditSession::PrefabCommand */
    EditorWorkspaceViewCommandData HierarchyEditSession::PrefabCommand(const HierarchyNodeId id, const PrefabHierarchyAction action) const {
        const auto *target = PrefabTarget(id);
        if (target == nullptr || !m_prefabProjection)
            return {};
        EditorWorkspaceViewCommandData result;
        result.command = EditorWorkspaceViewCommand::PrefabHierarchy;
        result.prefabHierarchy = PrefabHierarchyCommand{m_prefabProjection->documentSession, m_prefabProjection->publication,
                                                        m_prefabProjection->documentRevision, *target, action};
        return result;
    }
}  // namespace Horo::Editor
