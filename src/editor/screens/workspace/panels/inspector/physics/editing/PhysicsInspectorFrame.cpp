#include "PhysicsInspectorFrame.h"

#include "Horo/Editor/EditorUiComponents.h"

#include <cstddef>

namespace Horo::Editor {
    namespace {
        using namespace PhysicsInspectorWidgets;

        /** @brief Draws the staged body and records removal as part of the uncommitted draft. */
        void DrawBody(PhysicsInspectorDraft &draft, const EditorGuiContext &context) {
            if (!draft.body)
                return;
            Ui::Card card({.id = "physics_body"});
            card.DrawTitleBar({.id = "title", .title = Label(context, "workspace.physics.body"), .fonts = context.theme.fonts});
            if (card.BeginBody() && BeginFields()) {
                draft.dirty = Body(context, *draft.body) || draft.dirty;
                if (Action(context, "workspace.physics.remove_body")) {
                    draft.body.reset();
                    draft.dirty = true;
                }
                EndFields();
            }
            card.Finish();
        }

        /** @brief Draws collider fields in authored order within index-local control scopes. */
        void DrawColliders(PhysicsInspectorDraft &draft, const ColliderReferences references, const EditorGuiContext &context) {
            for (std::size_t index = 0; index < draft.colliders.size(); ++index) {
                auto &collider = draft.colliders[index];
                ImGui::PushID(static_cast<int>(index));
                Ui::Card card({.id = "physics_collider"});
                card.DrawTitleBar(
                    {.id = "title",
                     .title = Label(context, collider.value.sensor ? "workspace.physics.add_trigger" : "workspace.physics.collider"),
                     .fonts = context.theme.fonts});
                bool remove = false;
                if (card.BeginBody() && BeginFields()) {
                    draft.dirty = Collider(context, collider, references) || draft.dirty;
                    remove = Action(context, "workspace.physics.remove_collider");
                    EndFields();
                }
                card.Finish();
                ImGui::PopID();
                if (remove) {
                    draft.colliders.erase(draft.colliders.begin() + static_cast<std::ptrdiff_t>(index));
                    draft.dirty = true;
                    break;
                }
            }
        }

        /** @brief Keeps each constraint's two frames and typed parameters together in one card. */
        void DrawConstraints(PhysicsInspectorDraft &draft, const EditorGuiContext &context) {
            for (std::size_t index = 0; index < draft.constraints.size(); ++index) {
                ImGui::PushID(static_cast<int>(index));
                Ui::Card card({.id = "physics_constraint"});
                card.DrawTitleBar({.id = "title", .title = Label(context, "workspace.physics.constraint"), .fonts = context.theme.fonts});
                bool remove = false;
                if (card.BeginBody() && BeginFields()) {
                    draft.dirty = Constraint(context, draft.constraints[index]) || draft.dirty;
                    remove = Action(context, "workspace.physics.remove_constraint");
                    EndFields();
                }
                card.Finish();
                ImGui::PopID();
                if (remove) {
                    draft.constraints.erase(draft.constraints.begin() + static_cast<std::ptrdiff_t>(index));
                    draft.dirty = true;
                    break;
                }
            }
        }
    }  // namespace

    /** @copydoc DrawPhysicsInspectorFrame */
    PhysicsInspectorFrameAction DrawPhysicsInspectorFrame(PhysicsInspectorDraft &draft,
                                                          const PhysicsInspectorWidgets::ColliderReferences references,
                                                          const bool commandAvailable, const EditorGuiContext &context) {
        using enum PhysicsInspectorFrameAction;
        using namespace PhysicsInspectorWidgets;

        DrawBody(draft, context);
        DrawColliders(draft, references, context);
        DrawConstraints(draft, context);
        if (!draft.dirty || !BeginFields("physics_actions"))
            return None;

        const bool apply = Action(context, "workspace.physics.apply", commandAvailable, true);
        const bool cancel = Action(context, "workspace.physics.cancel") ||
                            (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false));
        EndFields();
        if (cancel)
            return Cancel;
        return apply ? Apply : None;
    }
}  // namespace Horo::Editor
