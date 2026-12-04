#include "editor/screens/workspace/panels/inspector/InspectorPanel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "Horo/Editor/SceneTransactionContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "editor/core/document/SceneDocumentValidation.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/core/workspace/ColliderViewportRequest.h"
#include "editor/screens/workspace/panels/inspector/physics/editing/PhysicsInspectorFrame.h"
#include "editor/screens/workspace/panels/inspector/physics/editing/PhysicsInspectorWidgets.h"

#include <algorithm>
#include <array>
#include <format>
#include <memory>
#include <string_view>

namespace Horo::Editor {
    namespace {
        using namespace PhysicsInspectorWidgets;

        /** @brief Draw stable contributor data without allocating label strings or using display names as control IDs. */
        void DrawColliderChild(const ColliderPresentation &child, const EditorWorkspaceViewModel &view,
                               EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
            const auto owner = std::ranges::find(view.objects, child.target.object, &SceneObject::id);
            const std::string_view name = owner == view.objects.end() ? std::string_view{"?"} : std::string_view{owner->name};
            std::array<char, MaximumSceneObjectNameBytes + 32> label{};
            const auto text = std::format_to_n(label.data(), label.size() - 1, "{} / {}", name, child.target.component.value);
            label[std::min(label.size() - 1, static_cast<std::size_t>(text.size))] = '\0';
            Ui::FieldLabel(label.data(), context.theme.fonts);
            if (child.diagnostic)
                Ui::Hint(Label(context, "workspace.physics.gizmo_unsupported"), context.theme.fonts);
            std::array<char, 48> identity{};
            static_cast<void>(
                std::format_to_n(identity.data(), identity.size() - 1, "{}:{}", child.target.object.value, child.target.component.value));
            ImGui::PushID(identity.data());
            if (Action(context, "workspace.physics.edit_child", child.editable && child.visible)) {
                auto selection =
                    ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper ? view.selectedColliders : std::vector<ColliderEditTarget>{};
                if (const auto selected = std::ranges::find(selection, child.target); selected == selection.end())
                    selection.push_back(child.target);
                else
                    selection.erase(selected);
                command.colliderPayload = std::make_shared<const ColliderViewportRequest>(
                    ColliderViewportRequest{view.PhysicsContext(), view.colliderSelectionRevision, std::move(selection), {}});
                command.command = EditorWorkspaceViewCommand::SelectPhysicsColliders;
            }
            ImGui::PopID();
        }

        /** @brief Build a compound selection only after its action has been activated. */
        void SelectCompoundChildren(const Runtime::PhysicsBodyReference body, const EditorWorkspaceViewModel &view,
                                    EditorWorkspaceViewCommandData &command, const std::size_t editableCount) {
            std::vector<ColliderEditTarget> children;
            children.reserve(editableCount);
            for (const auto &child : view.viewportColliders)
                if (child.body == body && child.editable && child.visible)
                    children.push_back(child.target);
            command.colliderPayload = std::make_shared<const ColliderViewportRequest>(
                ColliderViewportRequest{view.PhysicsContext(), view.colliderSelectionRevision, std::move(children), {}});
            command.command = EditorWorkspaceViewCommand::SelectPhysicsColliders;
        }

        /** @brief Select an explicit body's real contributors; allocate a selection batch only for an actual action. */
        void DrawColliderHierarchy(const SceneObject &object, const EditorWorkspaceViewModel &view, EditorWorkspaceViewCommandData &command,
                                   const EditorGuiContext &context) {
            if (!object.components.rigidBody)
                return;
            const Runtime::PhysicsBodyReference body{{object.id.value}, object.components.rigidBody->body};
            Ui::Card card({.id = "physics_compound_children"});
            card.DrawTitleBar(
                {.id = "title", .title = Label(context, "workspace.physics.compound_children"), .fonts = context.theme.fonts});
            if (card.BeginBody() && BeginFields()) {
                std::size_t editableCount = 0;
                for (const auto &child : view.viewportColliders) {
                    if (child.body != body)
                        continue;
                    DrawColliderChild(child, view, command, context);
                    if (child.editable && child.visible)
                        ++editableCount;
                }
                if (Action(context, "workspace.physics.edit_compound", editableCount != 0))
                    SelectCompoundChildren(body, view, command, editableCount);
                EndFields();
            }
            card.Finish();
        }

    }  // namespace

    /** @copydoc InspectorPanel::DrawPhysicsInspector */
    void InspectorPanel::DrawPhysicsInspector(const SceneObject &object, const EditorWorkspaceViewModel &viewModel,
                                              EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        using namespace PhysicsInspectorWidgets;
        if (m_physicsSession.Begin(object, viewModel.PhysicsContext(), viewModel.physicsSelectionRevision))
            m_physicsInputError = false;
        auto &draft = m_physicsSession.Draft();
        // Absent components use the normal add-component route. A dirty empty draft still needs Apply/Cancel for removal.
        if (!draft.body && draft.colliders.empty() && draft.constraints.empty() && !draft.dirty)
            return;
        Ui::FieldLabel(Label(context, "workspace.physics.title"), context.theme.fonts);

        const bool canEdit = viewModel.PhysicsContext().canEdit && !object.effectivelyLocked;
        if (!canEdit)
            Ui::Hint(Label(context, "workspace.physics.unavailable"), context.theme.fonts);
        ImGui::BeginDisabled(!canEdit);
        DrawColliderHierarchy(object, viewModel, command, context);
        const auto action = DrawPhysicsInspectorFrame(draft, {viewModel.physicsProfiles, viewModel.physicsMaterials},
                                                      command.command == EditorWorkspaceViewCommand::None, context);
        if (action == PhysicsInspectorFrameAction::Cancel) {
            m_physicsSession.Cancel();
            m_physicsInputError = false;
        } else if (action == PhysicsInspectorFrameAction::Apply) {
            auto request = m_physicsSession.Request();
            m_physicsInputError = request.HasError();
            if (request.HasValue()) {
                command.command = EditorWorkspaceViewCommand::UpdatePhysicsComponents;
                command.objectPayload = object.id;
                command.physicsPayload = std::move(request).Value();
            }
        }
        ImGui::EndDisabled();
        if (m_physicsInputError)
            Ui::ErrorText(Label(context, "workspace.physics.invalid_identity"), context.theme.fonts);
        if (!viewModel.physicsEditError.empty()) {
            Ui::ErrorText(Label(context, "workspace.physics.rejected"), context.theme.fonts);
            Ui::Hint(viewModel.physicsEditError.c_str(), context.theme.fonts);
        }
    }
}  // namespace Horo::Editor
