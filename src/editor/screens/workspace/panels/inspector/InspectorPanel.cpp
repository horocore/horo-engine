#include "editor/screens/workspace/panels/inspector/InspectorPanel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "editor/core/document/SceneDocumentValidation.h"
#include "contributions/InspectorContributionView.h"
#include "add_component/AddComponentMenu.h"
#include "editor/screens/workspace/docking/DefaultWorkspacePanelFactories.h"
#include "editor/screens/workspace/panels/inspector/InspectorPanelInternal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <memory>
#include <numbers>
#include <utility>
#include <variant>

namespace Horo::Editor {
    /** @copydoc CreateInspectorPanel */
    std::shared_ptr<IWorkspacePanel> CreateInspectorPanel() {
        return std::make_shared<InspectorPanel>();
    }

    using namespace InspectorPanelDetail;

    /** @copydoc InspectorPanelDetail::TryAdoptComponentRemoval */
    bool InspectorPanelDetail::TryAdoptComponentRemoval(const bool removeRequested, const SceneObject &object,
                                                        EditorWorkspaceViewCommandData &command, const ComponentType type) {
        using enum EditorWorkspaceViewCommand;
        if (!removeRequested || command.command != None)
            return false;
        command.command = RemoveComponentFromObject;
        command.objectPayload = object.id;
        command.componentTypePayload = type;
        return true;
    }

    namespace {
        /** @brief Resolves the selected object without exposing iterator details to the panel flow. */
        [[nodiscard]] const SceneObject *FindSelectedObject(const EditorWorkspaceViewModel &viewModel) noexcept {
            if (!viewModel.primarySelection.has_value())
                return nullptr;
            const auto selected = std::ranges::find(viewModel.objects, *viewModel.primarySelection, &SceneObject::id);
            return selected == viewModel.objects.end() ? nullptr : std::to_address(selected);
        }

        /** @brief Draws the object options trigger and dispatches its contextual commands. */
        void DrawObjectOptions(const SceneObject &object, EditorWorkspaceViewCommandData &command, const EditorGuiContext &context,
                                      const ObjectTitleLayout &layout, const ImVec2 rowOrigin, const float rowWidth, const char *tooltip) {
            const ImVec2 position{rowOrigin.x + rowWidth - layout.optionsWidth, rowOrigin.y + (layout.rowHeight - layout.optionsWidth) * 0.5F};
            ImGui::SetCursorScreenPos(position);
            ImGui::PushID("object_options");
            const bool pressed = ImGui::InvisibleButton("##button", {layout.optionsWidth, layout.optionsWidth});
            const bool hovered = ImGui::IsItemHovered();
            ImDrawList *drawList = ImGui::GetWindowDrawList();
            if (hovered)
                drawList->AddRectFilled(position, {position.x + layout.optionsWidth, position.y + layout.optionsWidth},
                                        Theme::U32(Theme::Hover()), 4.0F);
            const float iconInset = 6.0F * layout.uiScale;
            const float iconSize = 18.0F * layout.uiScale;
            Ui::DrawEditorIcon(drawList, Ui::UiIcon::MoreVertical, {position.x + iconInset, position.y + iconInset}, {iconSize, iconSize},
                               Theme::U32(hovered ? Theme::Text() : Theme::Muted()), context.theme.fonts.icon);
            if (hovered)
                Ui::ShowTooltip(tooltip, &context.theme.fonts);
            if (pressed)
                ImGui::OpenPopup("##menu");
            if (Ui::BeginMenuPopup("##menu")) {
                using enum EditorWorkspaceViewCommand;
                const bool canMutate = !object.effectivelyLocked && command.command == None;
                if (Ui::ContextMenuItem(context.localization.Get("editor", "workspace.hierarchy.duplicate").c_str(), nullptr,
                                        context.theme.fonts, Ui::ContextMenuItemTone::Normal, Ui::UiIconRegistry::Token(Ui::UiIcon::Duplicate),
                                        canMutate)) {
                    command.command = DuplicateObject;
                    command.objectPayload = object.id;
                }
                if (Ui::ContextMenuItem(context.localization.Get("editor", "workspace.hierarchy.delete").c_str(), nullptr, context.theme.fonts,
                                        Ui::ContextMenuItemTone::Danger, Ui::UiIconRegistry::Token(Ui::UiIcon::Delete), canMutate)) {
                    command.command = DeleteObject;
                    command.objectPayload = object.id;
                }
                Ui::EndMenuPopup();
            }
            ImGui::PopID();
        }

        /** @brief Draws the localized multi-selection heading without borrowing panel state. */
        void DrawMultiSelectionTitle(const std::size_t selectedObjectCount, const EditorGuiContext &context) {
            ImGui::SetCursorPos({14.0F, ImGui::GetCursorPosY() + 14.0F});
            const std::string label = std::format("{} {}", selectedObjectCount,
                                                  InspectorPanel::kTextScope.Text(context.localization, "inspector.objects_selected"));
            {
                Theme::ScopedTextStyle textStyle(context.theme.fonts.sansEmphasis, std::max(14.0F, Theme::TextPx::Title() * 0.92F),
                                                 Theme::FontPx::SansEmphasis);
                ImGui::PushStyleColor(ImGuiCol_Text, Theme::Text());
                ImGui::TextUnformatted(label.c_str());
                ImGui::PopStyleColor();
            }
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 10.0F);
        }
    }  // namespace

    /** @copydoc InspectorPanel::InspectorPanel */
    InspectorPanel::InspectorPanel() : IWorkspacePanel(kTextScope) {}

    /** @copydoc InspectorPanel::~InspectorPanel */
    InspectorPanel::~InspectorPanel() = default;

    void InspectorPanel::OnAttach(PanelContext &ctx) {
        if (ctx.extensionInspectors && ctx.extensionTheme)
            m_contributions = std::make_unique<InspectorContributionView>(*ctx.extensionInspectors, *ctx.extensionTheme);
        m_inputRouter = ctx.inputRouter;
        m_workspaceInputContext = ctx.workspaceInputContext;
    }

    void InspectorPanel::OnDetach() {
        m_contributions.reset();
        m_prefabEntry = nullptr;
        m_prefabPresentedTarget.reset();
        m_prefabPresentation.reset();
        m_nameInputContext.Reset();
        m_physicsSession.Clear();
        m_addComponents.ClearProjectBehaviors();
        m_navigationSession.Clear();
        m_inputRouter = nullptr;
        m_workspaceInputContext = nullptr;
    }

    /** @copydoc InspectorPanel::OnPresentationHidden */
    void InspectorPanel::OnPresentationHidden(EditorWorkspaceViewCommandData &) {
        m_nameInputContext.Reset();
    }

    void InspectorPanel::DrawIcon(ImDrawList *dl, const ImVec2 &pos, const ImVec2 &size, const ImU32 color) {
        const float ox = pos.x + (size.x - 14.0f) * 0.5f;
        const float oy = pos.y + (size.y - 14.0f) * 0.5f;

        // Simple inspector icon (list with details)
        dl->AddRect(ImVec2(ox + 2, oy + 2), ImVec2(ox + 12, oy + 12), color, 0.0f, 0, 1.5f);
        dl->AddLine(ImVec2(ox + 4, oy + 5), ImVec2(ox + 10, oy + 5), color, 1.5f);
        dl->AddLine(ImVec2(ox + 4, oy + 8), ImVec2(ox + 10, oy + 8), color, 1.5f);
    }

    void InspectorPanel::DrawPanel([[maybe_unused]] const ImVec2 &pos, const ImVec2 &size, const EditorWorkspaceViewModel &vm,
                                   EditorWorkspaceViewCommandData &cmd, const EditorGuiContext &ctx) {
        const float tabHeight = 36.0F * Theme::GetActiveTokens().sizes.uiScale;
        const std::array tabNames{
            InspectorPanel::kTextScope.Text(ctx.localization, "panel.inspector").c_str(),
            InspectorPanel::kTextScope.Text(ctx.localization, "panel.scene").c_str(),
        };
        m_activeTab = Ui::DrawSideDockTabs(tabNames, m_activeTab, ctx.theme.fonts);

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0F, 8.0F));
        ImGui::BeginChild("##Content", ImVec2(size.x, size.y - tabHeight), ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoSavedSettings);

        if (m_activeTab != 0) {
            Ui::Hint(InspectorPanel::kTextScope.Text(ctx.localization, "inspector.scene_unavailable").c_str(), ctx.theme.fonts);
            ImGui::EndChild();
            ImGui::PopStyleVar();
            return;
        }

        if (!vm.prefabSelection) {
            m_prefabEntry = nullptr;
            m_prefabPresentedTarget.reset();
            m_prefabPresentation.reset();
        }
        std::array<SceneObjectId, 1> fallbackSelection{};
        std::span<const SceneObjectId> selectedObjects = vm.selectedObjects;
        if (selectedObjects.empty() && vm.primarySelection.has_value()) {
            fallbackSelection.front() = *vm.primarySelection;
            selectedObjects = fallbackSelection;
        }
        if (vm.prefabSelection) {
            AdoptCommand(cmd, m_editSession.Clear());
            m_nameInputContext.Reset();
            DrawPrefabSelection(vm, cmd, ctx);
            DrawNavigationInspector(m_navigationSession, vm, cmd, ctx);
        } else if (!selectedObjects.empty() && FindSelectedObject(vm) != nullptr) {
            DrawSelection(vm, selectedObjects, cmd, ctx);
            if (selectedObjects.size() == 1) {
                if (const auto *selected = FindSelectedObject(vm); selected != nullptr)
                    DrawAddComponent(*selected, vm, cmd, ctx);
            }
        } else {
            m_physicsSession.Clear();
            m_addComponents.ClearProjectBehaviors();
            m_navigationSession.Clear();
            DrawEmptyState(cmd, ctx);
        }

        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    void InspectorPanel::DrawSelection(const EditorWorkspaceViewModel &viewModel, const std::span<const SceneObjectId> selectedObjects,
                                       EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        if (m_contributions) {
            m_contributions->SetInputAdmitted(m_inputRouter && m_workspaceInputContext &&
                                              m_inputRouter->IsContextActive(*m_workspaceInputContext));
            m_contributions->Synchronize(viewModel, selectedObjects);
        }
        AdoptCommand(command, m_editSession.BeginSelection(viewModel.objects, selectedObjects, viewModel.primarySelection,
                                                           viewModel.documentRevision));
        const SceneObject *primaryObject = FindSelectedObject(viewModel);
        if (primaryObject == nullptr)
            return;

        if (m_editSession.Draft().selectedObjectCount == 1) {
            const InspectorNameEdit nameEdit = DrawObjectTitleWidgets(*primaryObject, command, context);
            ApplyNameEdit(nameEdit, *primaryObject, command);
            DrawValidationMessageIfInvalid(IsValidSceneObjectName(m_editSession.Draft().name),
                                           InspectorPanel::kTextScope.Text(context.localization, "inspector.name_invalid"),
                                           context.theme.fonts, 6.0F, 4.0F);
        } else {
            m_physicsSession.Clear();
            m_addComponents.ClearProjectBehaviors();
            m_nameInputContext.Reset();
            DrawMultiSelectionTitle(m_editSession.Draft().selectedObjectCount, context);
        }

        const InspectorTransformEdit transformEdit = DrawTransformWidgets(context);
        ApplyTransformEdit(transformEdit, command);
        DrawValidationMessageIfInvalid(m_editSession.IsTransformValid(),
                                       InspectorPanel::kTextScope.Text(context.localization, "inspector.transform_invalid"),
                                       context.theme.fonts, 8.0F);

        DrawNavigationInspector(m_navigationSession, viewModel, command, context);
        if (m_editSession.Draft().selectedObjectCount == 1)
            DrawComponentEditors(*primaryObject, viewModel, command, context);
        else if (m_contributions)
            m_contributions->DrawMulti(viewModel, command, context);
    }

    void InspectorPanel::DrawAddComponent(const SceneObject &object, const EditorWorkspaceViewModel &viewModel,
                                          EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        const std::string addComponentLabel =
            "+  " + InspectorPanel::kTextScope.Text(context.localization, "inspector.add_component") + "###InspectorAddComponent";
        ImGui::PushStyleColor(ImGuiCol_Border, Theme::Accent());
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0F);
        const bool addComponentPressed = Ui::Button({.label = addComponentLabel.c_str(),
                                                     .size = {0.0F, 34.0F},
                                                     .variant = Ui::ButtonVariant::Secondary,
                                                     .font = context.theme.fonts.sans,
                                                     .componentSize = Ui::ComponentSize::Small,
                                                     .style = {.width = Ui::StyleWidth::FillAvailable}});
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        if (addComponentPressed) {
            ImGui::OpenPopup("AddComponentPopup");
        }

        if (Ui::BeginMenuPopup("AddComponentPopup")) {
            if (const auto synchronized = m_addComponents.SynchronizeBehaviors(viewModel.projectRoot, viewModel.availableBehaviorsRevision,
                                                                               viewModel.availableBehaviors);
                synchronized.HasError()) {
                Ui::ErrorText(synchronized.ErrorValue().message.c_str(), context.theme.fonts);
            } else {
                const auto state = MakeAddComponentContext(object, m_physicsSession.Draft(), viewModel.physicsContext.canEdit,
                                                          !viewModel.projectRoot.empty(), command.command == EditorWorkspaceViewCommand::None);
                if (const auto action = DrawAddComponentMenu(m_addComponents, state, context))
                    ApplyAddComponentAction(*action, object, viewModel.projectRoot, m_physicsSession, command);
            }
            Ui::EndMenuPopup();
        }
    }

    /** @copydoc InspectorPanelDetail::DrawBehaviorField */
    bool InspectorPanelDetail::DrawBehaviorField(Gameplay::BehaviorField &field, const std::span<const char *const, 2> enabledEntries,
                                                 const EditorGuiContext &context) {
        ImGui::PushID(field.name.c_str());
        const bool fieldCommitted = std::visit(BehaviorFieldVisitor{field, enabledEntries, context}, field.value);
        ImGui::PopID();
        return fieldCommitted;
    }

    void InspectorPanel::DrawBehaviors(const SceneObject &object, const EditorWorkspaceViewModel &viewModel,
                                       EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) const {
        const std::array<const char *, 2> enabledEntries{
            InspectorPanel::kTextScope.Text(context.localization, "value.off").c_str(),
            InspectorPanel::kTextScope.Text(context.localization, "value.on").c_str(),
        };
        for (const Gameplay::BehaviorComponent &attached : object.components.behaviors) {
            const auto descriptorIt =
                std::ranges::find(viewModel.availableBehaviors, attached.typeId, &Gameplay::BehaviorDescriptor::typeId);
            const Gameplay::BehaviorDescriptor *descriptor =
                descriptorIt == viewModel.availableBehaviors.end() ? nullptr : std::to_address(descriptorIt);
            ImGui::PushID(static_cast<int>(attached.instanceId.value));
            BehaviorCardResult result = DrawBehaviorCard(attached, descriptor, enabledEntries, context,
                                                         m_contributions ? m_contributions->CoveredFields(attached.instanceId, context)
                                                                         : std::span<const std::string>{});
            using enum EditorWorkspaceViewCommand;
            if (result.removeRequested && command.command == None) {
                command.command = RemoveBehaviorFromObject;
                command.objectPayload = object.id;
                command.behaviorInstancePayload = attached.instanceId;
                ImGui::PopID();
                continue;
            }
            if (result.committed && command.command == None) {
                command.command = UpdateBehaviorOnObject;
                command.objectPayload = object.id;
                command.behaviorPayload = std::move(result.edited);
            }
            if (m_contributions)
                m_contributions->Draw(attached.instanceId, viewModel, command, context);
            ImGui::PopID();
        }
    }

    InspectorNameEdit InspectorPanel::DrawObjectTitleWidgets(const SceneObject &object, EditorWorkspaceViewCommandData &command,
                                                             const EditorGuiContext &context) {
        InspectorObjectDraft &draft = m_editSession.Draft();
        const std::string &optionsLabel = InspectorPanel::kTextScope.Text(context.localization, "inspector.object_options");
        const ObjectTitleLayout layout = ResolveObjectTitleLayout();
        const ImVec2 rowOrigin = ImGui::GetCursorScreenPos();
        const float rowWidth = ImGui::GetContentRegionAvail().x;
        const bool nameWasValid = IsValidSceneObjectName(draft.name);
        const Ui::TextEditResult edit =
            Ui::DrawEditableTitle("object_name", draft.name, MaximumSceneObjectNameBytes, context.theme.fonts,
                                  {.leadingIcon = Ui::UiIcon::SceneObject, .trailingWidth = layout.trailingWidth, .error = !nameWasValid});
        const ImVec2 rowEnd = ImGui::GetCursorScreenPos();
        DrawObjectOptions(object, command, context, layout, rowOrigin, rowWidth, optionsLabel.c_str());
        ImGui::SetCursorScreenPos({rowEnd.x, rowEnd.y + 5.0F * layout.uiScale});

        if (edit.active && !m_nameInputContext.IsActive() && m_inputRouter != nullptr) {
            m_nameInputContext = m_inputRouter->PushContext(Input::InputContextId{"editor.inspector.object_name"},
                                                            Input::InputContextKind::FocusedGuiWidget);
        } else if (!edit.active) {
            m_nameInputContext.Reset();
        }
        return {
            .cancelled = edit.cancelled,
            .committed = edit.committed,
        };
    }

    InspectorTransformEdit InspectorPanel::DrawTransformWidgets(const EditorGuiContext &context) {
        InspectorObjectDraft &draft = m_editSession.Draft();
        Ui::Float3PropertyEditResult position;
        Ui::Float3PropertyEditResult rotation;
        Ui::Float3PropertyEditResult scale;
        ComponentTitleBarResult header;
        bool cancelRequested{false};
        {
            Ui::Card card(Ui::CardProps{.id = "##TransformCard"});
            header = DrawComponentTitleBar(card, InspectorPanel::kTextScope.Text(context.localization, "inspector.transform").c_str(),
                                           {.enabled = true, .canReset = true, .canToggleEnabled = false, .canRemove = false}, context);
            cancelRequested = m_editSession.HasTransformPreview() && IsInspectorCardEscapeRequested();
            if (card.BeginBody()) {
                position = Ui::DrawFloat3PropRow(InspectorPanel::kTextScope.Text(context.localization, "inspector.position").c_str(),
                                                 "position", draft.position, context.theme.fonts, 0.05F, draft.mixed.position);
                rotation = Ui::DrawFloat3PropRow(InspectorPanel::kTextScope.Text(context.localization, "inspector.rotation").c_str(),
                                                 "rotation", draft.rotationDegrees, context.theme.fonts, 0.25F, draft.mixed.rotation);
                scale = Ui::DrawFloat3PropRow(InspectorPanel::kTextScope.Text(context.localization, "inspector.scale").c_str(), "scale",
                                              draft.scale, context.theme.fonts, 0.05F, draft.mixed.scale);
            }
        }

        return {
            .changed = position.changed || rotation.changed || scale.changed,
            .committed = position.committed || rotation.committed || scale.committed,
            .cancelRequested = cancelRequested,
            .resetRequested = header.resetRequested,
            .changedAxes =
                {
                    .position = position.changedAxes,
                    .rotation = rotation.changedAxes,
                    .scale = scale.changedAxes,
                },
        };
    }

    void InspectorPanel::ApplyNameEdit(const InspectorNameEdit &edit, const SceneObject &object, EditorWorkspaceViewCommandData &command) {
        AdoptCommand(command, m_editSession.ApplyNameEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyTransformEdit(const InspectorTransformEdit &edit, EditorWorkspaceViewCommandData &command) {
        AdoptCommand(command, m_editSession.ApplyTransformEdit(edit, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyCameraEdit(const InspectorCameraEdit &edit, const SceneObject &object,
                                         EditorWorkspaceViewCommandData &command) {
        if (TryAdoptComponentRemoval(edit.removeRequested, object, command, ComponentType::Camera))
            return;
        AdoptCommand(command, m_editSession.ApplyCameraEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyLightEdit(const InspectorLightEdit &edit, const SceneObject &object,
                                        EditorWorkspaceViewCommandData &command) {
        if (TryAdoptComponentRemoval(edit.removeRequested, object, command, ComponentType::Light))
            return;
        AdoptCommand(command, m_editSession.ApplyLightEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyTriggerVolumeEdit(const InspectorTriggerVolumeEdit &edit, const SceneObject &object,
                                                EditorWorkspaceViewCommandData &command) {
        if (TryAdoptComponentRemoval(edit.removeRequested, object, command, ComponentType::TriggerVolume))
            return;
        AdoptCommand(command, m_editSession.ApplyTriggerVolumeEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyAudioSourceEdit(const InspectorAudioSourceEdit &edit, const SceneObject &object,
                                              EditorWorkspaceViewCommandData &command) {
        if (TryAdoptComponentRemoval(edit.removeRequested, object, command, ComponentType::AudioSource))
            return;
        AdoptCommand(command, m_editSession.ApplyAudioSourceEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyAudioListenerEdit(const InspectorAudioListenerEdit &edit, const SceneObject &object,
                                                EditorWorkspaceViewCommandData &command) {
        if (TryAdoptComponentRemoval(edit.removeRequested, object, command, ComponentType::AudioListener))
            return;
        AdoptCommand(command, m_editSession.ApplyAudioListenerEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::DrawEmptyState(EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        AdoptCommand(command, m_editSession.Clear());
        m_nameInputContext.Reset();

        ImGui::SetCursorPosX(14.0F);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 14.0F);
        Ui::Hint(InspectorPanel::kTextScope.Text(context.localization, "inspector.empty").c_str(), context.theme.fonts);
    }

    void InspectorPanel::AdoptCommand(EditorWorkspaceViewCommandData &destination, EditorWorkspaceViewCommandData source) {
        if (destination.command != EditorWorkspaceViewCommand::None || source.command == EditorWorkspaceViewCommand::None) {
            return;
        }
        destination = std::move(source);
    }
}  // namespace Horo::Editor
