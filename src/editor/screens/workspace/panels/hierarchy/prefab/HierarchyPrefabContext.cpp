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
        if (target == nullptr)
            return;
        if (eligible && Ui::ContextMenuItem(context.localization.Get("editor", "workspace.hierarchy.prefab.open_source").c_str(), nullptr,
                                            context.theme.fonts))
            emit(editSession_.PrefabCommand(id, OpenSource));
        if (eligible && Ui::ContextMenuItem(context.localization.Get("editor", "workspace.hierarchy.prefab.locate_instance").c_str(),
                                            nullptr, context.theme.fonts))
            emit(editSession_.PrefabCommand(id, LocateInstance));
        Ui::ContextMenuSeparator();
        if (eligible && !target->member &&
            Ui::ContextMenuItem(context.localization.Get("editor", "workspace.hierarchy.duplicate").c_str(), nullptr, context.theme.fonts))
            emit(editSession_.PrefabCommand(id, DuplicateInstance));
        if (eligible && !target->member &&
            Ui::ContextMenuItem(context.localization.Get("editor", "workspace.hierarchy.delete").c_str(), "Delete", context.theme.fonts,
                                Ui::ContextMenuItemTone::Danger))
            emit(editSession_.PrefabCommand(id, DeleteInstance));
    }
}  // namespace Horo::Editor
