#pragma once
/** @file AddComponentMenu.h @brief Registry-only menu rendering and typed selection dispatch. */
#include "AddComponentRegistry.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "editor/screens/workspace/panels/inspector/physics/editing/PhysicsInspectorSession.h"

namespace Horo::Editor {
    struct EditorWorkspaceViewCommandData;

    /** @brief Projects current scene and draft state into the component registry's availability inputs.
     * @param object Selected scene object whose behavior list is borrowed.
     * @param physics Current detached physics draft. @param physicsEditable Whether physics edits are allowed.
     * @param hasProject Whether a workspace project is open. @param canIssueCommand Whether another action reserved the command.
     * @return Menu state for this draw, valid while the selected object's behavior list stays unchanged. */
    [[nodiscard]] AddComponentContext MakeAddComponentContext(const SceneObject &object, const PhysicsInspectorDraft &physics,
                                                              bool physicsEditable, bool hasProject, bool canIssueCommand = true);

    /** @brief Draws current registered categories and entries; invokes no source/draft mutations.
     * @param registry Successfully synchronized catalog. @param state Current selection and draft.
     * @param context Borrowed presentation services. @return Selected allowed intent or no selection. */
    [[nodiscard]] std::optional<AddComponentAction> DrawAddComponentMenu(const AddComponentRegistry &registry,
                                                                         const AddComponentContext &state, const EditorGuiContext &context);
    /** @brief Translates a selected intent into existing commands or detached Physics drafts.
     * @param action Selected typed intent. @param object Current selected object.
     * @param projectRoot Exact workspace project root. @param physics Panel-owned detached Physics draft.
     * @param command Receives an existing canonical command; no document is published here. */
    void ApplyAddComponentAction(const AddComponentAction &action, const SceneObject &object, std::string_view projectRoot,
                                 PhysicsInspectorSession &physics, EditorWorkspaceViewCommandData &command);
}  // namespace Horo::Editor
