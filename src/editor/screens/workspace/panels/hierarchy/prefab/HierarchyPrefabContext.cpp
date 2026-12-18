#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/panels/hierarchy/HierarchyPanelView.h"

namespace Horo::Editor {
    /** @copydoc HierarchyPanelView::DrawPrefabContext */
    void HierarchyPanelView::DrawPrefabContext(const HierarchyNodeId id, const bool eligible, const HierarchyIntentSink &emit,
                                               const EditorGuiContext &context) const {
        using enum PrefabHierarchyAction;
        const auto *target = editSession_.PrefabTarget(id);
        if (!eligible || !target)
            return;
        const auto item = [&](const char *key, const PrefabHierarchyAction action, const bool enabled = true) {
            if (Ui::ContextMenuItem(context.localization.Get("editor", key).c_str(), nullptr, context.theme.fonts,
                                    Ui::ContextMenuItemTone::Normal, {}, enabled))
                emit(editSession_.PrefabCommand(id, action));
        };
        item("workspace.hierarchy.prefab.open_source", OpenSource);
        item("workspace.hierarchy.prefab.locate_instance", LocateInstance);
        if (target->member)
            return;
        Ui::ContextMenuSeparator();
        item("workspace.hierarchy.duplicate", DuplicateInstance);
        item("workspace.hierarchy.prefab.copy", CopyInstance);
        item("workspace.hierarchy.prefab.paste", PasteInstance, editSession_.CanPastePrefab());
        item("workspace.hierarchy.prefab.unpack", UnpackInstance);
        if (Ui::ContextMenuItem(context.localization.Get("editor", "workspace.hierarchy.delete").c_str(), "Delete", context.theme.fonts,
                                Ui::ContextMenuItemTone::Danger))
            emit(editSession_.PrefabCommand(id, DeleteInstance));
    }
}  // namespace Horo::Editor
