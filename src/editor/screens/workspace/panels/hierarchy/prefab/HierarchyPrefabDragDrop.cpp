#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/panels/hierarchy/HierarchyPanelView.h"

#include <cstring>
#include <type_traits>

namespace Horo::Editor {
    namespace {
        constexpr const char *PlacementPayload = "HORO_PREFAB_PLACEMENT";
        static_assert(std::is_trivially_copyable_v<PrefabHierarchyCommand>);

        /** @brief Copies one exact value-only gesture; the controller still validates every identity and revision. */
        void AcceptPlacement(const std::optional<SceneSource::SceneObjectId> parent, const HierarchyIntentSink &emit) {
            if (!ImGui::BeginDragDropTarget())
                return;
            if (const auto *payload = ImGui::AcceptDragDropPayload(PlacementPayload);
                payload != nullptr && payload->Data != nullptr && payload->DataSize == static_cast<int>(sizeof(PrefabHierarchyCommand))) {
                PrefabHierarchyCommand request;
                std::memcpy(&request, payload->Data, sizeof(request));
                request.action = PrefabHierarchyAction::ReparentInstance;
                request.destinationParent = parent;
                emit(HierarchyEditIntent{request});
            }
            ImGui::EndDragDropTarget();
        }
    }  // namespace

    /** @copydoc HierarchyPanelView::DrawPrefabDragDrop */
    void HierarchyPanelView::DrawPrefabDragDrop(const HierarchyNodeId id, const HierarchyIntentSink &emit,
                                                const EditorGuiContext &context) const {
        const auto *target = editSession_.PrefabTarget(id);
        if (target == nullptr) {
            AcceptPlacement(SceneSource::SceneObjectId{id}, emit);
            return;
        }
        if (target->member || !ImGui::BeginDragDropSource())
            return;
        const auto source = editSession_.PrefabCommand(id, PrefabHierarchyAction::ReparentInstance);
        if (const auto *request = std::get_if<PrefabHierarchyCommand>(&source)) {
            ImGui::SetDragDropPayload(PlacementPayload, request, sizeof(PrefabHierarchyCommand));
            Ui::Hint(context.localization.Get("editor", "workspace.hierarchy.prefab.instance").c_str(), context.theme.fonts);
        }
        ImGui::EndDragDropSource();
    }

    /** @copydoc HierarchyPanelView::AcceptPrefabRootDrop */
    void HierarchyPanelView::AcceptPrefabRootDrop(const HierarchyIntentSink &emit) const {
        AcceptPlacement(std::nullopt, emit);
    }
}  // namespace Horo::Editor
