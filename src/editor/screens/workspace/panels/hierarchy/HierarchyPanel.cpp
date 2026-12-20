#include "editor/screens/workspace/panels/hierarchy/HierarchyPanel.h"

#include "Horo/Editor/WorkspacePanelContext.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyTarget.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/docking/DefaultWorkspacePanelFactories.h"

#include <functional>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Translates the Hierarchy draw result to the enclosing workspace's frame command. */
        struct WorkspaceCommandWriter {
            EditorWorkspaceViewCommandData &command;

            void operator()(HierarchyPanelIntent intent) const {
                std::visit(*this, std::move(intent));
            }

            void operator()(std::monostate) const {
                command = {};
            }

            void operator()(HierarchySelectionIntent intent) const {
                command = {
                    .command = intent.action == HierarchySelectionIntent::Action::Delete ? EditorWorkspaceViewCommand::DeleteSelectedObjects
                                                                                         : EditorWorkspaceViewCommand::SelectObject,
                    .objectSelection = ObjectSelectionRequest{std::move(intent.objects), intent.primary},
                };
            }

            void operator()(const HierarchyPrimitiveIntent &intent) const {
                command = {
                    .command = EditorWorkspaceViewCommand::CreatePrimitive,
                    .objectPayload = intent.parent,
                    .primitivePayload = intent.primitive,
                };
            }

            void operator()(const HierarchyDuplicateIntent &intent) const {
                command = {.command = EditorWorkspaceViewCommand::DuplicateObject, .objectPayload = intent.object};
            }

            void operator()(HierarchyRenameIntent intent) const {
                command = {
                    .command = EditorWorkspaceViewCommand::UpdateObjectName,
                    .objectPayload = intent.object,
                    .stringPayload = std::move(intent.name),
                };
            }

            void operator()(const HierarchyMoveIntent &intent) const {
                command = {.command = EditorWorkspaceViewCommand::ReparentObject,
                           .hierarchyDrop = HierarchyObjectDrop{intent.object, intent.parent, intent.revision}};
            }

            void operator()(const HierarchyEditorStateIntent &intent) const {
                command = {
                    .command = EditorWorkspaceViewCommand::UpdateObjectEditorState,
                    .objectPayload = intent.object,
                    .editorStatePayload = intent.state,
                };
            }

            void operator()(const PrefabHierarchyCommand &intent) const {
                if (intent.action != PrefabHierarchyAction::ReparentInstance)
                    command = {};
                command.command = EditorWorkspaceViewCommand::PrefabHierarchy;
                command.prefabHierarchy = intent;
            }

            void operator()(HierarchyEditIntent intent) const {
                std::visit(*this, std::move(intent));
            }

            void operator()(const HierarchyPrefabCreationIntent &intent) const {
                command.command = EditorWorkspaceViewCommand::CreatePrefabFromSelection;
                command.objectPayload = intent.object;
            }

            void operator()(HierarchyAssetPlacementIntent intent) const {
                command.command = intent.action == HierarchyAssetPlacementIntent::Action::Instantiate
                                      ? EditorWorkspaceViewCommand::InstantiateAsset
                                      : EditorWorkspaceViewCommand::PreviewAssetPlacement;
                command.assetSceneDrop = std::move(intent.drop);
            }
        };
    }  // namespace

    /** @copydoc CreateHierarchyPanel */
    std::shared_ptr<IWorkspacePanel> CreateHierarchyPanel() {
        return std::make_shared<HierarchyPanel>();
    }

    /** @copydoc HierarchyPanel::OnAttach */
    void HierarchyPanel::OnAttach(PanelContext &context) {
        view_.Attach(context.inputRouter, context.workspaceInputContext);
    }

    /** @copydoc HierarchyPanel::OnDetach */
    void HierarchyPanel::OnDetach() {
        view_.Detach();
    }

    /** @copydoc HierarchyPanel::OnPresentationHidden */
    void HierarchyPanel::OnPresentationHidden(EditorWorkspaceViewCommandData &) {
        view_.ResetTransientInput();
    }

    /** @copydoc HierarchyPanel::DrawIcon */
    void HierarchyPanel::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) {
        HierarchyPanelView::DrawIcon(drawList, position, size, color);
    }

    /** @copydoc HierarchyPanel::DrawPanel */
    void HierarchyPanel::DrawPanel(const ImVec2 &, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                                   EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        const HierarchyPanelFrame frame{
            .session = {.objects = viewModel.objects,
                        .documentRevision = viewModel.documentRevision,
                        .hierarchyRevealObject = viewModel.hierarchyRevealObject,
                        .hierarchyRevealRevision = viewModel.hierarchyRevealRevision,
                        .primarySelection = viewModel.primarySelection,
                        .selectedObjects = viewModel.selectedObjects,
                        .prefabHierarchy = viewModel.prefabHierarchy,
                        .prefabSelection = viewModel.PrefabSelection()},
            .prefabPostCommitError = viewModel.prefabPostCommitError ? &*viewModel.prefabPostCommitError : nullptr,
            .prefabHierarchyError = viewModel.prefabHierarchyError ? &*viewModel.prefabHierarchyError : nullptr,
            .prefabHierarchyUnavailable = viewModel.prefabHierarchyUnavailable,
            .projectName = viewModel.projectName,
        };
        const WorkspaceCommandWriter writer{command};
        view_.Draw(size, frame, std::cref(writer), context);
    }
}  // namespace Horo::Editor
