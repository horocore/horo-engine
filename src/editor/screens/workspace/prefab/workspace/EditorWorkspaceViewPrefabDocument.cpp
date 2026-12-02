#include "Horo/Editor/DocumentRecoveryService.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/GuiLiveReload.h"
#include "Horo/Editor/IWorkspacePanel.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/WorkspacePanelRegistry.h"
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Prefab/PrefabDocument.h"
#include "PrefabNameDrafts.h"
#include "editor/screens/workspace/EditorWorkspaceActiveDocument.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/prefab/document/PrefabDocumentPresentation.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <format>
#include <imgui.h>
#include <memory>
#include <string>

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceView::PrefabNameDrafts::Refresh */
    void EditorWorkspaceView::PrefabNameDrafts::Refresh(const PrefabDocumentSnapshot &source) {
        if (fence && fence->owner == source.fence.owner && fence->instance == source.fence.instance &&
            fence->revision == source.fence.revision)
            return;
        const auto &objects = source.source->Data().objects;
        names.resize(objects.size());
        for (std::size_t index = 0; index < names.size(); ++index) {
            auto &draft = names[index];
            draft.fill('\0');
            std::ranges::copy(objects[index].name, draft.begin());
        }
        widgetScope = std::format("{}/{}", source.fence.owner.ToString(), source.fence.instance.Value());
        fence = source.fence;
    }

    /** @copydoc EditorWorkspaceView::DrawPrefabSourceFields */
    void EditorWorkspaceView::DrawPrefabSourceFields(const PrefabDocumentSnapshot &source,
                                                     EditorWorkspaceViewCommandData &outCommand) const {
        if (!m_prefabNameDrafts)
            m_prefabNameDrafts = std::make_unique<PrefabNameDrafts>();
        auto &drafts = *m_prefabNameDrafts;
        drafts.Refresh(source);
        ImGui::PushID(drafts.widgetScope.c_str());
        ImGui::BeginChild("##prefab_source", {0, ImGui::GetContentRegionAvail().y / 3.0F});
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(source.source->Data().objects.size()));
        while (clipper.Step())
            for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
                const auto slot = static_cast<std::size_t>(index);
                const auto &object = source.source->Data().objects[slot];
                auto &draft = drafts.names[slot];
                std::array<char, 16> id{};
                const auto converted = std::to_chars(id.data(), id.data() + id.size(), object.localId.value);
                ImGui::PushID(id.data(), converted.ptr);
                ImGui::BeginDisabled(source.externalConflict);
                if (Ui::InputTextControl("##name", draft.data(), draft.size(), m_context.theme.fonts,
                                         {.hint = m_context.localization.Get("editor", "workspace.prefab_document.name").c_str(),
                                          .componentSize = Ui::ComponentSize::Medium})) {
                    outCommand.command = EditorWorkspaceViewCommand::PrefabDocument;
                    outCommand.prefabFence = source.fence;
                    outCommand.prefabEdit = RenamePrefabObject{object.localId, std::string{draft.data()}};
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
        ImGui::EndChild();
        ImGui::PopID();
    }

    /** @copydoc EditorWorkspaceView::DrawPrefabDocument */
    bool EditorWorkspaceView::DrawPrefabDocument(const ActivePrefabDocument &document, const EditorWorkspaceViewModel &viewportModel,
                                                 EditorWorkspaceViewCommandData &outCommand) const {
        if (!document.document)
            return false;
        const auto &source = *document.document;
        const auto action = [&](const char *key, const PrefabDocumentAction intent, const bool enabled) {
            if (Ui::Button(
                    {.label = m_context.localization.Get("editor", key).c_str(), .enabled = enabled, .font = m_context.theme.fonts.sans})) {
                outCommand.command = EditorWorkspaceViewCommand::PrefabDocument;
                outCommand.prefabFence = source.fence;
                outCommand.prefabAction = intent;
                if (intent == PrefabDocumentAction::Recover || intent == PrefabDocumentAction::DiscardRecovery)
                    outCommand.prefabRecovery = document.recovery;
                if (intent == PrefabDocumentAction::Reload || intent == PrefabDocumentAction::DiscardAndReload)
                    outCommand.prefabExternalComparison = source.externalComparison;
            }
        };
        action("workspace.documents.save", PrefabDocumentAction::Save, source.dirty && !source.externalConflict);
        action("workspace.prefab_document.save_as", PrefabDocumentAction::SaveAs, source.dirty);
        action("workspace.prefab_document.undo", PrefabDocumentAction::Undo, source.canUndo && !source.externalConflict);
        action("workspace.prefab_document.redo", PrefabDocumentAction::Redo, source.canRedo && !source.externalConflict);
        action("workspace.prefab_document.reload", PrefabDocumentAction::Reload, !source.dirty);
        if (source.externalConflict)
            action("workspace.prefab_document.compare", PrefabDocumentAction::CompareExternal,
                   static_cast<bool>(source.externalComparison));
        action("workspace.prefab_document.recover", PrefabDocumentAction::Recover,
               document.recovery && !source.dirty && document.recovery->acceptedSource == source.acceptedSource);
        action("workspace.prefab_document.discard_recovery", PrefabDocumentAction::DiscardRecovery, document.recoveryAvailable);
        action("workspace.prefab_document.discard_reload", PrefabDocumentAction::DiscardAndReload, source.dirty || source.externalConflict);
        action("workspace.prefab_document.discard_close", PrefabDocumentAction::DiscardAndClose, source.dirty);
        if (document.documentError)
            Ui::ErrorText(document.documentError->message.c_str(), m_context.theme.fonts);
        if (document.postCommitError)
            Ui::ErrorText(m_context.localization.Get("editor", "workspace.prefab_document.save_as_refresh").c_str(), m_context.theme.fonts);
        if (source.externalConflict)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                            m_context.localization.Get("editor", source.keepExternalDraft ? "workspace.prefab_document.kept"
                                                                                          : "workspace.prefab_document.conflict"),
                            Theme::ConsoleWarning(), m_context.theme.fonts);
        DrawPrefabSourceFields(source, outCommand);
        const auto &panels = m_panelRegistry.GetAllPanels();
        if (const auto viewport = std::ranges::find_if(panels,
                                                       [](const auto &entry) {
            return entry->GetId() == "horo.viewport";
        });
            source.stageActive && viewport != panels.end()) {
            EditorWorkspaceViewCommandData previewOnly;
            GuiLive::InvokeVirtual<&IWorkspacePanel::DrawPanel>(m_context.theme.liveReload, **viewport, ImGui::GetCursorScreenPos(),
                                                                ImGui::GetContentRegionAvail(), viewportModel, previewOnly, m_context);
        } else
            Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                            m_context.localization.Get("editor", "workspace.prefab_document.preview_unavailable"), Theme::Muted(),
                            m_context.theme.fonts);
        return true;
    }
}  // namespace Horo::Editor
