#include "editor/screens/workspace/panels/inspector/InspectorPanel.h"

#include "EditorPlayState.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/GuiLiveReload.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/SceneTransactionContext.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "Horo/Foundation/PathUtils.h"
#include "Horo/Gameplay/BehaviorDescriptor.h"
#include "add_component/AddComponentMenu.h"
#include "component_fields/InspectorBehaviorCard.h"
#include "component_fields/InspectorComponentWidgets.h"
#include "contributions/InspectorContributionView.h"
#include "editor/core/document/SceneDocumentValidation.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyProjection.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyTarget.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/docking/DefaultWorkspacePanelFactories.h"
#include "editor/screens/workspace/docking/WorkspacePathText.h"
#include "editor/screens/workspace/panels/inspector/InspectorPanelInternal.h"
#include "editor/screens/workspace/project_settings/WorkspaceAudioPreviewPresentation.h"
#include "navigation/NavigationInspectorView.h"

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
        /** @brief Translates detached edit actions into the workspace's existing dispatch contract. */
        struct WorkspaceEditCommand {
            using Command = EditorWorkspaceViewCommand;

            EditorWorkspaceViewCommandData operator()(std::monostate) const {
                return {};
            }

            EditorWorkspaceViewCommandData operator()(InspectorActions::RenameObject &&action) const {
                return {.command = Command::UpdateObjectName, .objectPayload = action.object, .stringPayload = std::move(action.name)};
            }

            EditorWorkspaceViewCommandData operator()(InspectorActions::PreviewTransform &&action) const {
                return {.command = Command::PreviewObjectTransform, .transformUpdates = std::move(action.updates)};
            }

            EditorWorkspaceViewCommandData operator()(InspectorActions::CommitTransform &&action) const {
                return {.command = Command::CommitObjectTransform, .transformUpdates = std::move(action.updates)};
            }

            EditorWorkspaceViewCommandData operator()(const InspectorActions::CancelTransformPreview &action) const {
                return {.command = Command::CancelObjectTransformPreview, .objectPayload = action.object};
            }

            EditorWorkspaceViewCommandData operator()(const InspectorActions::PreviewLight &action) const {
                return {.command = Command::PreviewLightComponent, .objectPayload = action.object, .lightPayload = action.value};
            }

            EditorWorkspaceViewCommandData operator()(const InspectorActions::CancelLightPreview &action) const {
                return {.command = Command::CancelLightComponentPreview, .objectPayload = action.object};
            }

            EditorWorkspaceViewCommandData operator()(InspectorActions::UpdateCamera &&action) const {
                return {.command = Command::UpdateCameraComponent,
                        .objectPayload = action.object,
                        .cameraPayload = std::move(action.value)};
            }

            EditorWorkspaceViewCommandData operator()(const InspectorActions::UpdateLight &action) const {
                return {.command = Command::UpdateLightComponent, .objectPayload = action.object, .lightPayload = action.value};
            }

            EditorWorkspaceViewCommandData operator()(InspectorActions::UpdateTriggerVolume &&action) const {
                return {.command = Command::UpdateTriggerVolumeComponent,
                        .objectPayload = action.object,
                        .triggerVolumePayload = std::move(action.value)};
            }

            EditorWorkspaceViewCommandData operator()(InspectorActions::UpdateAudioSource &&action) const {
                return {.command = Command::UpdateAudioSourceComponent,
                        .objectPayload = action.object,
                        .audioSourcePayload = std::move(action.value)};
            }

            EditorWorkspaceViewCommandData operator()(InspectorActions::UpdateAudioListener &&action) const {
                return {.command = Command::UpdateAudioListenerComponent,
                        .objectPayload = action.object,
                        .audioListenerPayload = std::move(action.value)};
            }

            EditorWorkspaceViewCommandData operator()(InspectorActions::UpdateCharacter &&action) const {
                return {.command = Command::UpdateCharacterComponent,
                        .objectPayload = action.object,
                        .characterPayload = std::move(action.value)};
            }
        };

        /** @brief Resolves the selected object without exposing iterator details to the panel flow. */
        [[nodiscard]] const SceneObject *FindSelectedObject(const EditorWorkspaceViewModel &viewModel) noexcept {
            if (!viewModel.primarySelection.has_value())
                return nullptr;
            const auto selected = std::ranges::find(viewModel.objects, *viewModel.primarySelection, &SceneObject::id);
            return selected == viewModel.objects.end() ? nullptr : std::to_address(selected);
        }

        /** @brief Maps a typed preview failure to localized copy. */
        const char *PreviewFailureMessage(const Error &error) {
            const auto &code = error.code.Value();
            if (code == GuiLive::HostSymbol<&AudioComponentPreviewErrors::MissingAsset>().code.Value())
                return "workspace.inspector.audio.asset_missing";
            if (code == GuiLive::HostSymbol<&AudioComponentPreviewErrors::MissingListener>().code.Value())
                return "workspace.inspector.audio.listener_missing";
            if (code == GuiLive::HostSymbol<&AudioComponentPreviewErrors::MissingBus>().code.Value())
                return "workspace.inspector.audio.bus_missing";
            if (code == GuiLive::HostSymbol<&AudioComponentPreviewErrors::ProviderUnavailable>().code.Value())
                return "workspace.inspector.audio.provider_missing";
            if (code == GuiLive::HostSymbol<&AudioComponentPreviewErrors::Busy>().code.Value())
                return "workspace.inspector.audio.busy";
            if (code == GuiLive::HostSymbol<&AudioComponentPreviewErrors::Stale>().code.Value())
                return "workspace.inspector.audio.stale";
            return "workspace.inspector.audio.preview_failed";
        }

        /** @brief Maps frontend progress to read-only Inspector feedback. */
        const char *PreviewPhaseMessage(const Audio::AudioFrontendPhase phase) {
            using enum Audio::AudioFrontendPhase;
            switch (phase) {
                case Active:
                    return "workspace.inspector.audio.preview_active";
                case Closed:
                    return "workspace.inspector.audio.preview_closed";
                case Closing:
                case Retained:
                    return "workspace.inspector.audio.preview_closing";
                default:
                    return "workspace.inspector.audio.preview_opening";
            }
        }

        /** @brief Draws the object options trigger and dispatches its contextual commands. */
        void DrawObjectOptions(const SceneObject &object, EditorWorkspaceViewCommandData &command, const EditorGuiContext &context,
                               const ObjectTitleLayout &layout, const ImVec2 rowOrigin, const float rowWidth, const char *tooltip) {
            const ImVec2 position{rowOrigin.x + rowWidth - layout.optionsWidth,
                                  rowOrigin.y + (layout.rowHeight - layout.optionsWidth) * 0.5F};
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
                                        context.theme.fonts, Ui::ContextMenuItemTone::Normal,
                                        Ui::UiIconRegistry::Token(Ui::UiIcon::Duplicate), canMutate)) {
                    command.command = DuplicateObject;
                    command.objectPayload = object.id;
                }
                if (Ui::ContextMenuItem(context.localization.Get("editor", "workspace.hierarchy.delete").c_str(), nullptr,
                                        context.theme.fonts, Ui::ContextMenuItemTone::Danger, Ui::UiIconRegistry::Token(Ui::UiIcon::Delete),
                                        canMutate)) {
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
        m_navigationRequest.reset();
        m_inputRouter = nullptr;
        m_workspaceInputContext = nullptr;
    }

    /** @copydoc InspectorPanel::OnPresentationHidden */
    void InspectorPanel::OnPresentationHidden(EditorWorkspaceViewCommandData &) {
        m_nameInputContext.Reset();
        m_navigationRequest.reset();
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
        m_navigationRequest.reset();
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

        if (!vm.PrefabSelection()) {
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
        if (vm.PrefabSelection()) {
            AdoptEditAction(cmd, m_editSession.Clear());
            m_nameInputContext.Reset();
            DrawPrefabSelection(vm, cmd, ctx);
            DrawNavigationInspector(vm, cmd, ctx);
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
        AdoptEditAction(command, m_editSession.BeginSelection(viewModel.objects, selectedObjects, viewModel.primarySelection,
                                                              viewModel.documentRevision, viewModel.PhysicsContext().session));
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

        DrawNavigationInspector(viewModel, command, context);
        if (m_editSession.Draft().selectedObjectCount == 1)
            DrawComponentEditors(*primaryObject, viewModel, command, context);
        else if (m_contributions)
            m_contributions->DrawMulti(command, context);
    }

    void InspectorPanel::DrawComponentEditors(const SceneObject &object, const EditorWorkspaceViewModel &viewModel,
                                              EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        namespace Widgets = InspectorComponentWidgets;
        InspectorObjectDraft &draft = m_editSession.Draft();
        if (object.components.camera.has_value()) {
            const InspectorCameraEdit cameraEdit = Widgets::DrawCamera(draft.camera, context);
            ApplyCameraEdit(cameraEdit, object, command);
            DrawValidationMessageIfInvalid(m_editSession.IsCameraValid(),
                                           InspectorPanel::kTextScope.Text(context.localization, "inspector.camera_invalid"),
                                           context.theme.fonts, 8.0F);
        }
        if (object.components.light.has_value()) {
            const InspectorLightEdit lightEdit = Widgets::DrawLight(draft.light, context);
            ApplyLightEdit(lightEdit, object, command);
            DrawValidationMessageIfInvalid(m_editSession.IsLightValid(),
                                           InspectorPanel::kTextScope.Text(context.localization, "inspector.light_invalid"),
                                           context.theme.fonts, 8.0F);
        }
        if (object.components.triggerVolume.has_value()) {
            const InspectorTriggerVolumeEdit triggerEdit = Widgets::DrawTriggerVolume(draft.triggerVolume, context);
            ApplyTriggerVolumeEdit(triggerEdit, object, command);
        }
        if (object.components.audioSource.has_value()) {
            const InspectorAudioSourceEdit audioEdit = Widgets::DrawAudioSource(draft.audioSource, draft.audioSoundIdentity, context);
            ApplyAudioSourceEdit(audioEdit, object, command);
            DrawAudioPreview(object, viewModel, command, context);
            DrawValidationMessageIfInvalid(m_editSession.IsAudioSourceValid(),
                                           InspectorPanel::kTextScope.Text(context.localization, "inspector.audio_source_invalid"),
                                           context.theme.fonts, 8.0F);
        }
        if (object.components.characterController && draft.characterController) {
            if (const auto edit =
                    Widgets::DrawCharacter(draft.characterController, draft.characterBindings, context, viewModel.characterSurfaces.get());
                !TryAdoptComponentRemoval(edit.removeRequested, object, command, ComponentType::CharacterController))
                AdoptEditAction(command, m_editSession.ApplyCharacterEdit(edit, object, command.command == EditorWorkspaceViewCommand::None,
                                                                          viewModel.characterSurfaces.get()));
            DrawValidationMessageIfInvalid(m_editSession.IsCharacterValid(),
                                           InspectorPanel::kTextScope.Text(context.localization, "inspector.character.invalid"),
                                           context.theme.fonts, 8.0F);
        }
        if (object.components.audioListener.has_value()) {
            const InspectorAudioListenerEdit audioEdit = Widgets::DrawAudioListener(draft.audioListener, context);
            ApplyAudioListenerEdit(audioEdit, object, command);
            DrawValidationMessageIfInvalid(m_editSession.IsAudioListenerValid(),
                                           InspectorPanel::kTextScope.Text(context.localization, "inspector.audio_listener_invalid"),
                                           context.theme.fonts, 8.0F);
        }
        DrawPhysicsInspector(object, viewModel, command, context);
        DrawBehaviors(object, viewModel, command, context);
    }

    /** @copydoc InspectorPanel::DrawAudioPreview */
    void InspectorPanel::DrawAudioPreview(const SceneObject &object, const EditorWorkspaceViewModel &model,
                                          EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        namespace Widgets = InspectorComponentWidgets;
        const bool cleanDraft = m_editSession.Draft().audioSource == object.components.audioSource;
        const bool canSubmit = command.command == EditorWorkspaceViewCommand::None;
        Widgets::AudioPreviewView preview{
            .canStart = canSubmit && cleanDraft && object.components.audioSource->enabled && m_editSession.IsAudioSourceValid(),
            .canStop = canSubmit,
        };
        const auto &audio = model.AudioPreview();
        if (!audio.available)
            preview.failure = &context.localization.Get("editor", "workspace.inspector.audio.provider_missing");
        else if (audio.failure)
            preview.failure = &context.localization.Get("editor", PreviewFailureMessage(*audio.failure));
        else if (audio.snapshot && audio.snapshot->output)
            preview.progress = &context.localization.Get("editor", PreviewPhaseMessage(audio.snapshot->output->phase));

        switch (Widgets::DrawAudioPreview(preview, context)) {
            case Widgets::AudioPreviewAction::Start:
                command.command = EditorWorkspaceViewCommand::StartAudioComponentPreview;
                command.objectPayload = object.id;
                command.audioPreviewRevision = model.documentRevision;
                break;
            case Widgets::AudioPreviewAction::Stop:
                command.command = EditorWorkspaceViewCommand::StopAudioComponentPreview;
                break;
            case Widgets::AudioPreviewAction::None:
                break;
        }
    }

    /** @copydoc InspectorPanel::DrawNavigationInspector */
    void InspectorPanel::DrawNavigationInspector(const EditorWorkspaceViewModel &view, EditorWorkspaceViewCommandData &command,
                                                 const EditorGuiContext &context) {
        const NavigationInspectorView frame{
            .selection = {.context = view.PhysicsContext(),
                          .selectionRevision = view.selectionRevision,
                          .selection = view.selectedObjects,
                          .objects = view.objects,
                          .prefab = view.PrefabSelection(),
                          .publication = view.prefabHierarchy,
                          .definitions = view.navigationDefinitions},
            .editError = view.navigationEditError,
            .canEdit = !view.sceneExternalConflict && view.playState == EditorPlayState::Idle &&
                       (!view.PrefabSelection() || !view.prefabHierarchyUnavailable),
            .canSubmit = command.command == EditorWorkspaceViewCommand::None,
        };
        if (auto request = DrawNavigationInspectorView(m_navigationSession, frame, context)) {
            m_navigationRequest = StagedNavigationRequest{ImGui::GetCurrentContext(), ImGui::GetFrameCount(), std::move(*request)};
            command.command = EditorWorkspaceViewCommand::UpdateNavigationComponents;
        }
    }

    /** @copydoc InspectorPanel::TakeNavigationInspectorRequest */
    std::optional<NavigationInspectorRequest> InspectorPanel::TakeNavigationInspectorRequest() {
        auto staged = std::exchange(m_navigationRequest, std::nullopt);
        if (!staged || staged->context != ImGui::GetCurrentContext() || staged->frame != ImGui::GetFrameCount())
            return std::nullopt;
        return std::move(staged->request);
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
                const auto state =
                    MakeAddComponentContext(object, m_physicsSession.Draft(), viewModel.PhysicsContext().canEdit,
                                            !viewModel.projectRoot.empty(), command.command == EditorWorkspaceViewCommand::None);
                if (const auto action = DrawAddComponentMenu(m_addComponents, state, context))
                    ApplyAddComponentAction(*action, object, viewModel.projectRoot, m_physicsSession, command);
            }
            Ui::EndMenuPopup();
        }
    }

    void InspectorPanel::DrawBehaviors(const SceneObject &object, const EditorWorkspaceViewModel &viewModel,
                                       EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) const {
        const std::array<const char *, 2> enabledEntries{
            InspectorPanel::kTextScope.Text(context.localization, "value.off").c_str(),
            InspectorPanel::kTextScope.Text(context.localization, "value.on").c_str(),
        };
        DrawReplicationDiagnostics(viewModel.replicationInspector.get(), context);
        for (const Gameplay::BehaviorComponent &attached : object.components.behaviors) {
            const auto descriptorIt =
                std::ranges::find(viewModel.availableBehaviors, attached.typeId, &Gameplay::BehaviorDescriptor::typeId);
            const Gameplay::BehaviorDescriptor *descriptor =
                descriptorIt == viewModel.availableBehaviors.end() ? nullptr : std::to_address(descriptorIt);
            ImGui::PushID(static_cast<int>(attached.instanceId.value));
            BehaviorCardResult result =
                DrawBehaviorCard(attached, descriptor, enabledEntries, context,
                                 m_contributions ? m_contributions->CoveredFields(attached.instanceId) : std::span<const std::string>{},
                                 viewModel.replicationInspector.get());
            using enum EditorWorkspaceViewCommand;
            if (result.removeRequested && command.command == None) {
                command.command = RemoveBehaviorFromObject;
                command.objectPayload = object.id;
                command.behaviorInstancePayload = attached.instanceId;
                ImGui::PopID();
                continue;
            }
            if (result.committed && command.command == None) {
                command.behaviorPayload = std::make_shared<const Gameplay::BehaviorComponent>(std::move(result.edited));
                command.command = UpdateBehaviorOnObject;
                command.objectPayload = object.id;
            }
            if (result.openScript && command.command == None && !viewModel.projectRoot.empty()) {
                command.sourceOpenRequest = SourceOpenRequest{
                    .path = Foundation::Paths::Resolve(WorkspaceNativePath(viewModel.projectRoot), *result.openScript),
                    .origin = SourceOpenOrigin::Command,
                    .mode = SourceOpenMode::EmbeddedOnly,
                };
                command.command = OpenSourceFile;
            }
            if (m_contributions)
                m_contributions->Draw(attached.instanceId, command, context);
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
        AdoptEditAction(command, m_editSession.ApplyNameEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyTransformEdit(const InspectorTransformEdit &edit, EditorWorkspaceViewCommandData &command) {
        AdoptEditAction(command, m_editSession.ApplyTransformEdit(edit, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyCameraEdit(const InspectorCameraEdit &edit, const SceneObject &object,
                                         EditorWorkspaceViewCommandData &command) {
        if (TryAdoptComponentRemoval(edit.removeRequested, object, command, ComponentType::Camera))
            return;
        AdoptEditAction(command, m_editSession.ApplyCameraEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyLightEdit(const InspectorLightEdit &edit, const SceneObject &object,
                                        EditorWorkspaceViewCommandData &command) {
        if (TryAdoptComponentRemoval(edit.removeRequested, object, command, ComponentType::Light))
            return;
        AdoptEditAction(command, m_editSession.ApplyLightEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyTriggerVolumeEdit(const InspectorTriggerVolumeEdit &edit, const SceneObject &object,
                                                EditorWorkspaceViewCommandData &command) {
        if (TryAdoptComponentRemoval(edit.removeRequested, object, command, ComponentType::TriggerVolume))
            return;
        AdoptEditAction(command, m_editSession.ApplyTriggerVolumeEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyAudioSourceEdit(const InspectorAudioSourceEdit &edit, const SceneObject &object,
                                              EditorWorkspaceViewCommandData &command) {
        if (TryAdoptComponentRemoval(edit.removeRequested, object, command, ComponentType::AudioSource))
            return;
        AdoptEditAction(command, m_editSession.ApplyAudioSourceEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::ApplyAudioListenerEdit(const InspectorAudioListenerEdit &edit, const SceneObject &object,
                                                EditorWorkspaceViewCommandData &command) {
        if (TryAdoptComponentRemoval(edit.removeRequested, object, command, ComponentType::AudioListener))
            return;
        AdoptEditAction(command, m_editSession.ApplyAudioListenerEdit(edit, object, command.command == EditorWorkspaceViewCommand::None));
    }

    void InspectorPanel::DrawEmptyState(EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        AdoptEditAction(command, m_editSession.Clear());
        m_nameInputContext.Reset();

        ImGui::SetCursorPosX(14.0F);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 14.0F);
        Ui::Hint(InspectorPanel::kTextScope.Text(context.localization, "inspector.empty").c_str(), context.theme.fonts);
    }

    /** @copydoc InspectorPanel::AdoptEditAction */
    void InspectorPanel::AdoptEditAction(EditorWorkspaceViewCommandData &destination, InspectorEditAction action) {
        if (destination.command == EditorWorkspaceViewCommand::None && !std::holds_alternative<std::monostate>(action))
            destination = std::visit(WorkspaceEditCommand{}, std::move(action));
    }
}  // namespace Horo::Editor
