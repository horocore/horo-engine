#include "ViewportPanel.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "editor/renderer/EditorViewportRenderer.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "ViewportOverlay.h"
#include "ViewportPlayCaptions.h"
#include "ViewportSceneReview.h"
#include "ViewportStreamingPreview.h"
#include "editor/screens/workspace/assets/AssetSceneDrop.h"
#include "editor/screens/workspace/terrain/viewport/TerrainViewportTool.h"
#include "visualizers/light/LightMarkerLayer.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>
#include <variant>

namespace Horo::Editor {
    namespace {
        /** @brief Projects only the current-frame values used by pointer interactions. */
        ViewportInteractionView MakeViewportInteractionView(const EditorWorkspaceViewModel &view) {
            std::optional<TransformGizmoTarget> target;
            if (view.primarySelection) {
                const auto selected = std::ranges::find(view.objects, *view.primarySelection, &SceneObject::id);
                if (selected != view.objects.end())
                    target = TransformGizmoTarget{selected->id, selected->localTransform, selected->effectivelyLocked};
            }
            return {
                .transform = {.viewportCamera = view.viewportCamera,
                              .activeTransformTool = view.activeTransformTool,
                              .activeTransformSpace = view.activeTransformSpace,
                              .target = target,
                              .primarySelectionWorldTransform = view.primarySelectionWorldTransform,
                              .primarySelectionPreviewWorldTransform = view.primarySelectionPreviewWorldTransform,
                              .primarySelectionParentWorldTransform = view.primarySelectionParentWorldTransform},
                .primarySelection = view.primarySelection,
                .viewportColliders = view.viewportColliders,
                .selectedColliders = view.selectedColliders,
                .physicsContext = view.physicsContext,
                .colliderSelectionRevision = view.colliderSelectionRevision,
                .sceneEditMode = view.playState == EditorPlayState::Idle,
                .hasSelectionBounds = view.primarySelectionWorldBounds.has_value(),
            };
        }

        /** @brief Routes a detached transform gesture to the existing document preview or history handler. */
        void EmitTransformIntent(const TransformGizmoIntent &intent, EditorWorkspaceViewCommandData &command) {
            switch (intent.action) {
                case TransformGizmoAction::None:
                    return;
                case TransformGizmoAction::Cancel:
                    command.command = EditorWorkspaceViewCommand::CancelObjectTransformPreview;
                    return;
                case TransformGizmoAction::Preview:
                    command.command = EditorWorkspaceViewCommand::PreviewObjectTransform;
                    break;
                case TransformGizmoAction::Commit:
                    command.command = EditorWorkspaceViewCommand::CommitObjectTransform;
                    break;
            }
            command.objectPayload = intent.object;
            command.transformPayload = intent.transform;
        }

        /** @brief Routes camera motion, picking or focus to the workspace. */
        void EmitViewportNavigationIntent(const ViewportNavigationIntent &intent, EditorWorkspaceViewCommandData &command) {
            if (const auto *focus = std::get_if<ViewportFocusSelection>(&intent)) {
                command.command = EditorWorkspaceViewCommand::FocusViewportSelection;
                command.floatPayload = focus->aspect;
            } else if (const auto *navigation = std::get_if<EditorViewportNavigationDelta>(&intent)) {
                command.command = EditorWorkspaceViewCommand::NavigateViewport;
                command.viewportNavigationPayload = *navigation;
            } else if (const auto *pick = std::get_if<ViewportPickRequest>(&intent)) {
                command.command = EditorWorkspaceViewCommand::PickViewport;
                command.viewportPickPayload = *pick;
            }
        }

        /** @brief Sends the gesture selected by viewport input arbitration to the workspace dispatcher. */
        void EmitInteractionIntent(ViewportInteractionIntent intent, EditorWorkspaceViewCommandData &command) {
            if (const auto *navigation = std::get_if<ViewportNavigationIntent>(&intent)) {
                EmitViewportNavigationIntent(*navigation, command);
            } else if (const auto *transform = std::get_if<TransformGizmoIntent>(&intent)) {
                EmitTransformIntent(*transform, command);
            } else if (auto *collider = std::get_if<ColliderViewportIntent>(&intent)) {
                command.command = collider->action == ColliderViewportAction::Select ? EditorWorkspaceViewCommand::SelectPhysicsColliders
                                                                                     : EditorWorkspaceViewCommand::CommitPhysicsColliders;
                command.colliderPayload = std::move(collider->request);
            }
        }

        /** @brief Only an object transform preview needs rollback at the document owner. */
        void EmitInteractionCancellation(ViewportInteractionCancellation cancellation, EditorWorkspaceViewCommandData &command) {
            if (cancellation == ViewportInteractionCancellation::ObjectTransformPreview)
                command.command = EditorWorkspaceViewCommand::CancelObjectTransformPreview;
        }

        /** @brief Presents captions only over the active desktop Play camera. */
        void DrawDesktopPlayCaptions(ImDrawList &draw, ImVec2 origin, ImVec2 extent, const EditorWorkspaceViewModel &view,
                                     const EditorGuiContext &context) {
            if (context.playCaptions && view.playViewSource == EditorPlayViewSource::AuthoredCamera &&
                (view.playState == EditorPlayState::Playing || view.playState == EditorPlayState::Paused))
                DrawViewportPlayCaptions(draw, origin, extent, context.theme.fonts, *context.playCaptions);
        }

        [[nodiscard]] std::optional<AssetSceneDragPayload> ReadAssetPayload(const ImGuiPayload *payload) {
            if (payload == nullptr || !payload->IsDataType(AssetSceneDragPayloadType) || payload->Data == nullptr ||
                payload->DataSize != sizeof(AssetSceneDragPayload))
                return std::nullopt;
            AssetSceneDragPayload result;
            std::memcpy(&result, payload->Data, sizeof(result));
            if (result.assetId.back() != '\0' || result.assetType.back() != '\0')
                return std::nullopt;
            return result;
        }

        /** @brief Resolves the canonical scene transform only from the current host-owned selection. */
        [[nodiscard]] bool ContributionSelectionEditable(const EditorWorkspaceViewModel &viewModel) {
            bool editable = false;
            if (viewModel.primarySelection) {
                const auto selected = std::ranges::find(viewModel.objects, *viewModel.primarySelection, &SceneObject::id);
                editable = selected != viewModel.objects.end() && selected->effectivelyVisible && !selected->effectivelyLocked &&
                           viewModel.primarySelectionWorldTransform.has_value() &&
                           viewModel.primarySelectionParentWorldTransform.has_value();
            }
            return editable;
        }

        /** @brief Resolves provider semantic tones through the active host theme without exposing rendering resources. */
        [[nodiscard]] ImU32 ContributionLineColor(const Extensions::EditorViewportTone tone) {
            switch (tone) {
                case Extensions::EditorViewportTone::Neutral:
                    return Theme::U32(Theme::Text());
                case Extensions::EditorViewportTone::X:
                    return Theme::U32(Theme::Err());
                case Extensions::EditorViewportTone::Y:
                    return Theme::U32(Theme::Ok());
                default:
                    return Theme::U32(Theme::Accent());
            }
        }

        [[nodiscard]] bool ResolveLightMarkerInteraction(const Result<std::optional<SceneObjectId>> &clickedLight, bool &failureReported,
                                                         EditorWorkspaceViewCommandData &command) {
            if (clickedLight.HasError()) {
                if (!failureReported)
                    LOG_ERROR("editor.viewport", "Viewport light marker projection failed: %s", clickedLight.ErrorValue().message.c_str());
                failureReported = true;
                return false;
            }
            failureReported = false;
            if (!clickedLight.Value().has_value())
                return true;
            command.command = EditorWorkspaceViewCommand::SelectObject;
            command.objectPayload = *clickedLight.Value();
            return false;
        }
    }  // namespace

    /** @copydoc ViewportPanel::GetId */
    std::string ViewportPanel::GetId() const {
        return "horo.viewport";
    }

    /** @copydoc ViewportPanel::GetDisplayName */
    std::string ViewportPanel::GetDisplayName() const {
        return "workspace.panel.viewport";
    }

    /** @copydoc ViewportPanel::GetDefaultDockArea */
    WorkspaceDockArea ViewportPanel::GetDefaultDockArea() const {
        return WorkspaceDockArea::Document;
    }

    /** @copydoc ViewportPanel::GetObservedEventTypes */
    std::vector<std::string> ViewportPanel::GetObservedEventTypes() const {
        return {"SceneDocumentChangedEvent", "SelectionChangedEvent"};
    }

    /** @copydoc ViewportPanel::OnAttach */
    void ViewportPanel::OnAttach(PanelContext &context) {
        contributions_ = context.extensionViewport;
        offerAgentViewportReview_ = context.offerAgentViewportReview;
        viewportRenderer_ = context.viewportRenderer;
        navigationOverlays_ = context.navigationOverlays;
        navigationProjectRoot_ = context.projectRoot;
        inputRouter_ = context.inputRouter;
        workspaceInputContext_ = context.workspaceInputContext;
        if (context.inputRouter != nullptr && context.workspaceInputContext != nullptr)
            interaction_.Attach(*context.inputRouter, *context.workspaceInputContext);
    }

    /** @copydoc ViewportPanel::OnDetach */
    void ViewportPanel::OnDetach() {
        worldSourceTool_.Cancel();
        terrainTool_->Cancel();
        interaction_.Detach();
        contributions_ = nullptr;
        offerAgentViewportReview_ = {};
        activeContribution_ = {};
        inputRouter_ = nullptr;
        workspaceInputContext_ = nullptr;
        viewportRenderer_ = nullptr;
        gridOverride_.reset();
        navigationOverlays_ = nullptr;
        navigationLayer_ = {};
        navigationProjectRoot_.clear();
    }

    /** @copydoc ViewportPanel::OnPresentationHidden */
    void ViewportPanel::OnPresentationHidden(EditorWorkspaceViewCommandData &command) {
        worldSourceTool_.Cancel();
        terrainTool_->Cancel();
        if (!activeContribution_)
            return;
        interaction_.CancelContribution();
        const auto cancellation = interaction_.ConsumePendingCancellation();
        if (cancellation != ViewportInteractionCancellation::None && command.command == EditorWorkspaceViewCommand::None) {
            command = {};
            EmitInteractionCancellation(cancellation, command);
        }
        activeContribution_ = {};
        contributionFrame_.count = 0;
    }

    /** @copydoc ViewportPanel::DrawIcon */
    void ViewportPanel::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) {
        const float originX = position.x + (size.x - 14.0F) * 0.5F;
        const float originY = position.y + (size.y - 14.0F) * 0.5F;
        drawList->AddRect(ImVec2(originX + 2.0F, originY + 3.0F), ImVec2(originX + 12.0F, originY + 11.0F), color, 1.0F, 0, 1.5F);
        drawList->AddCircle(ImVec2(originX + 7.0F, originY + 7.0F), 2.0F, color, 0, 1.5F);
    }

    /** @copydoc ViewportPanel::DrawPanel */
    void ViewportPanel::DrawPanel(const ImVec2 &position, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                                  EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
        ImGui::BeginChild("##Content", ImVec2(size.x, size.y), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);

        if (viewModel.agentSceneReview) {
            if (const auto decision = DrawViewportSceneReview(*viewModel.agentSceneReview, context.theme.fonts, context.localization)) {
                command.command = EditorWorkspaceViewCommand::ResolveAgentSceneReview;
                command.agentSceneReviewDecision = *decision;
            }
        }
        ImDrawList &drawList = *ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = size.x;
        const float height = viewModel.agentSceneReview ? std::max(0.0F, ImGui::GetContentRegionAvail().y) : size.y;
        const ViewportSurfaceLayout surfaceLayout{
            .origin = origin,
            .width = width,
            .height = height,
        };

        if (DrawTerrainSource(drawList, surfaceLayout, viewModel, command, context)) {
            ImGui::EndChild();
            ImGui::PopStyleVar();
            return;
        }
        RequestViewportExtent(width, height);
        ConfigureRenderer(viewModel, context);
        const EditorViewportTextureView textureView =
            viewportRenderer_ != nullptr ? viewportRenderer_->TextureView() : EditorViewportTextureView{};
        const bool hasRenderedViewport = viewportRenderer_ != nullptr && viewportRenderer_->IsReady() && textureView.IsValid();
        DrawViewportSurface(drawList, surfaceLayout, textureView, hasRenderedViewport);

        if (std::ranges::any_of(viewModel.prefabDocuments, [&](const auto &entry) {
            return entry.identity.instance == viewModel.workspacePanelHost.ActiveDocument();
        })) {
            OnPresentationHidden(command);
            // Source-local controls own this stage. Scene picking, overlays and drag/drop
            // cannot bind its isolated runtime projection to the containing Scene document.
            if (!hasRenderedViewport)
                DrawViewportMissingRendererMessage(origin, {width, height}, context.localization);
            ImGui::EndChild();
            ImGui::PopStyleVar();
            return;
        }

        if (navigationOverlays_ && hasRenderedViewport)
            navigationLayer_.Draw(*navigationOverlays_, {.projectRoot = navigationProjectRoot_,
                                                         .scenePath = viewModel.navigationScenePath,
                                                         .camera = viewModel.viewportCamera,
                                                         .origin = origin,
                                                         .size = {width, height},
                                                         .depthRange = viewportRenderer_->ClipDepthRange(),
                                                         .gui = context,
                                                         .dirty = viewModel.isDirty || viewModel.sceneExternalConflict});
        if (activeContribution_ && (!hasRenderedViewport || width <= 0 || height <= 0)) {
            interaction_.CancelContribution();
            ConsumePendingInteractionCancellation(command);
            activeContribution_ = {};
        }
        if (hasRenderedViewport && width > 0.0F && height > 0.0F) {
            const auto depthRange = viewportRenderer_->ClipDepthRange();
            DrawInteractiveViewport(drawList, surfaceLayout, viewModel, command, context, depthRange);
            DrawViewportStreamingPreview(drawList, origin, {width, height},
                                         {.binding = viewModel.worldViewport,
                                          .camera = viewModel.viewportCamera,
                                          .geometry = viewModel.worldStreamingPreview.get(),
                                          .error = viewModel.worldStreamingPreviewError ? &*viewModel.worldStreamingPreviewError : nullptr},
                                         context, depthRange);
            DrawDesktopPlayCaptions(drawList, origin, {width, height}, viewModel, context);
        } else
            EmitInteractionCancellation(interaction_.CancelForUnavailableSurface(), command);

        const ViewportOverlayAction overlay =
            DrawViewportOverlay(origin, {width, height},
                                ViewportOverlayState{.camera = viewModel.viewportCamera,
                                                     .tool = viewModel.activeTransformTool,
                                                     .gridVisible = gridOverride_.value_or(context.settings.settings.gridOverlay),
                                                     .canFocusSelection = viewModel.primarySelectionWorldBounds.has_value(),
                                                     .objectCount = viewModel.objects.size(),
                                                     .canReviewWithAgent =
                                                         offerAgentViewportReview_ && viewModel.playState == EditorPlayState::Idle},
                                context.theme.fonts, context.localization);
        if (overlay.projection) {
            command.command = EditorWorkspaceViewCommand::ChangeViewportProjection;
            command.viewportProjectionPayload = *overlay.projection;
        } else if (overlay.axisView) {
            command.command = EditorWorkspaceViewCommand::AlignViewportToAxis;
            command.viewportAxisPayload = *overlay.axisView;
        } else if (overlay.tool) {
            command.command = EditorWorkspaceViewCommand::ChangeTransformTool;
            command.transformToolPayload = *overlay.tool;
        } else if (overlay.focusSelection && viewModel.primarySelectionWorldBounds && height > 0.0F) {
            command.command = EditorWorkspaceViewCommand::FocusViewportSelection;
            command.floatPayload = width / height;
        }
        if (overlay.toggleGrid)
            gridOverride_ = !gridOverride_.value_or(context.settings.settings.gridOverlay);
        if (overlay.reviewWithAgent)
            offerAgentViewportReview_(command);
        if (!hasRenderedViewport)
            DrawViewportMissingRendererMessage(origin, {width, height}, context.localization);

        ImGui::EndChild();
        ImGui::PopStyleVar();
        static_cast<void>(position);
    }

    void ViewportPanel::ConfigureRenderer(const EditorWorkspaceViewModel &viewModel, const EditorGuiContext &context) const {
        if (viewportRenderer_ == nullptr)
            return;
        viewportRenderer_->RequestGrid(EditorViewportGridOptions{
            .visible = gridOverride_.value_or(context.settings.settings.gridOverlay),
        });
        EditorViewportLightVisualizerOptions lightVisualizer;
        if (const bool prefab = std::ranges::any_of(viewModel.prefabDocuments,
                                                    [&](const auto &entry) {
            return entry.identity.instance == viewModel.workspacePanelHost.ActiveDocument();
        });
            !prefab && viewModel.primarySelection.has_value()) {
            const auto selected =
                std::ranges::find(viewModel.viewportLights, *viewModel.primarySelection, &ViewportLightPresentation::object);
            if (selected != viewModel.viewportLights.end())
                lightVisualizer.selectedLight = selected->light;
        }
        viewportRenderer_->RequestLightVisualizer(lightVisualizer);
    }

    void ViewportPanel::CancelAssetPlacementPreview(EditorWorkspaceViewCommandData &command) {
        if (!assetPlacementPreviewActive_)
            return;
        command = {};
        command.command = EditorWorkspaceViewCommand::CancelAssetPlacementPreview;
        assetPlacementPreviewActive_ = false;
    }

    void ViewportPanel::DrawAssetPlacementHint(ImDrawList &drawList, const ViewportSurfaceLayout &layout, const ImVec2 pointer,
                                               const EditorGuiContext &context) {
        const std::string &hint = ViewportPanel::kTextScope.Text(context.localization, "asset_drop_hint");
        const ImVec2 hintSize = ImGui::CalcTextSize(hint.c_str());
        const ImVec2 hintMin{std::clamp(pointer.x + 14.0F, layout.origin.x + 8.0F, layout.origin.x + layout.width - hintSize.x - 20.0F),
                             std::clamp(pointer.y + 18.0F, layout.origin.y + 8.0F, layout.origin.y + layout.height - hintSize.y - 16.0F)};
        drawList.AddRectFilled(hintMin, {hintMin.x + hintSize.x + 12.0F, hintMin.y + hintSize.y + 8.0F}, Theme::U32(Theme::Bg0()),
                               Theme::Layout::Radius);
        drawList.AddText({hintMin.x + 6.0F, hintMin.y + 4.0F}, Theme::U32(Theme::Text()), hint.c_str());
    }

    bool ViewportPanel::HandleAcceptedAssetDrop(const ImGuiPayload *accepted, ImDrawList &drawList, const ViewportSurfaceLayout &layout,
                                                const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &command,
                                                const EditorGuiContext &context, const Math::ClipDepthRange depthRange) {
        const std::optional<AssetSceneDragPayload> payload = ReadAssetPayload(accepted);
        if (!payload.has_value()) {
            CancelAssetPlacementPreview(command);
            return false;
        }

        const AssetSceneDropPolicyResult policy = EvaluateAssetSceneDrop(*payload);
        drawList.AddRect(layout.origin, {layout.origin.x + layout.width, layout.origin.y + layout.height},
                         Theme::U32(policy.canInstantiate ? Theme::Accent() : Theme::Err()), 3.0F, 0, 2.0F);
        if (!policy.canInstantiate) {
            CancelAssetPlacementPreview(command);
            return true;
        }

        const ImVec2 pointer = ImGui::GetMousePos();
        const AssetSceneDropRequest request{
            .assetId = payload->assetId.data(),
            .assetType = payload->assetType.data(),
            .absoluteAssetPath = payload->absolutePath.data(),
            .parent = std::nullopt,
            .target = AssetSceneDropTarget::Viewport,
            .normalizedX = std::clamp((pointer.x - layout.origin.x) / layout.width, 0.0F, 1.0F),
            .normalizedY = std::clamp((pointer.y - layout.origin.y) / layout.height, 0.0F, 1.0F),
            .aspect = layout.width / layout.height,
            .depthRange = depthRange,
            .documentRevision = viewModel.documentRevision,
            .fence = payload->fence,
        };
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            CancelAssetPlacementPreview(command);
            assetPlacementCancelled_ = true;
        } else if (!assetPlacementCancelled_) {
            command = {};
            command.command =
                accepted->IsDelivery() ? EditorWorkspaceViewCommand::InstantiateAsset : EditorWorkspaceViewCommand::PreviewAssetPlacement;
            command.assetSceneDrop = request;
            assetPlacementPreviewActive_ = !accepted->IsDelivery();
            DrawAssetPlacementHint(drawList, layout, pointer, context);
        }
        return true;
    }

    bool ViewportPanel::AcceptViewportAssetDrop(ImDrawList &drawList, const ViewportSurfaceLayout &layout,
                                                const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &command,
                                                const EditorGuiContext &context, const Math::ClipDepthRange depthRange) {
        if (ImGui::GetDragDropPayload() == nullptr)
            assetPlacementCancelled_ = false;
        if (!ImGui::BeginDragDropTarget()) {
            CancelAssetPlacementPreview(command);
            return false;
        }
        const ImGuiPayload *accepted =
            ImGui::AcceptDragDropPayload(AssetSceneDragPayloadType,
                                         ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
        const bool active = HandleAcceptedAssetDrop(accepted, drawList, layout, viewModel, command, context, depthRange);
        ImGui::EndDragDropTarget();
        return active;
    }

    /** @copydoc ViewportPanel::CancelUnavailableContribution */
    bool ViewportPanel::CancelUnavailableContribution(Extensions::EditorViewportTool tool, bool eligible,
                                                      EditorWorkspaceViewCommandData &command) {
        if (!activeContribution_ || (contributions_ && eligible && contributions_->IsLive(activeContribution_, tool)))
            return false;
        interaction_.CancelContribution();
        ConsumePendingInteractionCancellation(command);
        activeContribution_ = {};
        return true;
    }

    /** @copydoc ViewportPanel::ConsumePendingInteractionCancellation */
    void ViewportPanel::ConsumePendingInteractionCancellation(EditorWorkspaceViewCommandData &command) {
        EmitInteractionCancellation(interaction_.ConsumePendingCancellation(), command);
    }

    /** @copydoc ViewportPanel::PrepareContributions */
    Extensions::EditorViewportPick ViewportPanel::PrepareContributions(const ViewportSurfaceLayout &layout,
                                                                       Extensions::EditorViewportTool tool, bool editable, bool canPick) {
        contributionFrame_.count = 0;
        if (!contributions_)
            return {};
        contributions_->Extract(contributionFrame_, tool, editable, true);
        if (!canPick || !editable)
            return {};
        const auto pointer = ImGui::GetMousePos();
        return contributions_->Pick(contributionFrame_, (pointer.x - layout.origin.x) / layout.width,
                                    (pointer.y - layout.origin.y) / layout.height, layout.width, layout.height);
    }

    /** @copydoc ViewportPanel::RenderContributions */
    void ViewportPanel::RenderContributions(ImDrawList &drawList, const ViewportSurfaceLayout &layout) const {
        drawList.PushClipRect(layout.origin, {layout.origin.x + layout.width, layout.origin.y + layout.height}, true);
        for (std::size_t i = 0; i < contributionFrame_.count; ++i) {
            const auto &line = contributionFrame_.lines[i].line;
            const ImU32 color = ContributionLineColor(line.tone);
            drawList.AddLine({layout.origin.x + line.x0 * layout.width, layout.origin.y + line.y0 * layout.height},
                             {layout.origin.x + line.x1 * layout.width, layout.origin.y + line.y1 * layout.height}, color, line.thickness);
        }
        drawList.PopClipRect();
    }

    /** @copydoc ViewportPanel::PrepareViewportInput */
    bool ViewportPanel::PrepareViewportInput(const ViewportSurfaceLayout &layout, bool inputEligible, bool surfaceInteractive) {
        if (!surfaceInteractive)
            return false;
        ImGui::SetCursorScreenPos(layout.origin);
        ImGui::InvisibleButton("##ViewportSurface", {layout.width, layout.height},
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        return inputEligible && ImGui::IsItemHovered();
    }

    /** @copydoc ViewportPanel::ViewportInputEligible */
    bool ViewportPanel::ViewportInputEligible() const noexcept {
        return inputRouter_ != nullptr && workspaceInputContext_ != nullptr &&
               (inputRouter_->IsContextActive(*workspaceInputContext_) ||
                (interaction_.IsActive() && !inputRouter_->HasHigherPriorityContext(Input::InputContextKind::EditorToolCapture)));
    }

    void ViewportPanel::DrawInteractiveViewport(ImDrawList &drawList, const ViewportSurfaceLayout &layout,
                                                const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &command,
                                                const EditorGuiContext &context, const Math::ClipDepthRange depthRange) {
        const ImVec2 pointer = ImGui::GetMousePos();
        const auto statusRow =
            ResolveViewportStatusRow(layout.origin, {layout.width, layout.height}, viewModel.objects.size(), context.localization);
        const bool pointerOverStatus =
            pointer.y >= statusRow.objectsPosition.y && pointer.y <= statusRow.objectsPosition.y + statusRow.height;
        const bool pointerOverControls =
            navigationLayer_.CapturesPointer() || pointerOverStatus ||
            (pointer.y >= layout.origin.y && pointer.y <= ResolveViewportToolbar(layout.origin, {layout.width, layout.height}).bottom);
        const bool inputEligible = ViewportInputEligible();
        const bool surfaceInteractive = !pointerOverControls || interaction_.IsActive();
        const bool surfaceHovered = PrepareViewportInput(layout, inputEligible, surfaceInteractive);
        if (!surfaceInteractive)
            CancelAssetPlacementPreview(command);
        const auto tool = static_cast<Extensions::EditorViewportTool>(viewModel.activeTransformTool);
        const bool editable = viewModel.selectedColliders.empty() && ContributionSelectionEditable(viewModel);
        if (CancelUnavailableContribution(tool, editable && inputEligible, command))
            return;
        const auto contributedPick =
            PrepareContributions(layout, tool, editable,
                                 surfaceHovered && !interaction_.IsActive() && ImGui::GetDragDropPayload() == nullptr);
        const bool assetDragActive =
            inputEligible && surfaceInteractive && AcceptViewportAssetDrop(drawList, layout, viewModel, command, context, depthRange);
        const WorldSourceViewportTool::Frame sourceFrame{
            .draw = drawList,
            .origin = layout.origin,
            .size = {layout.width, layout.height},
            .view = {.worldViewport = viewModel.worldViewport,
                     .viewportCamera = viewModel.viewportCamera,
                     .worldSourceError = viewModel.worldSourceError,
                     .objectCount = viewModel.objects.size(),
                     .sceneEditMode = viewModel.playState == EditorPlayState::Idle},
            .depth = depthRange,
            .eligible = inputEligible && !interaction_.IsActive() && !assetDragActive};
        std::optional<WorldSourceToolCommand> sourceIntent;
        const bool sourceToolActive = worldSourceTool_.Draw(sourceFrame, sourceIntent, context);
        if (sourceIntent) {
            command.command = EditorWorkspaceViewCommand::WorldSourceTool;
            command.worldSource = std::move(sourceIntent);
        }
        const Result<std::optional<SceneObjectId>> clickedLight =
            DrawViewportLightMarkers({.drawList = drawList,
                                      .origin = layout.origin,
                                      .width = layout.width,
                                      .height = layout.height,
                                      .camera = viewModel.viewportCamera,
                                      .depthRange = depthRange,
                                      .acceptInput = surfaceHovered && !interaction_.IsActive() && !assetDragActive && !sourceToolActive &&
                                                     !contributedPick && viewModel.selectedColliders.empty()},
                                     viewModel.viewportLights, viewModel.primarySelection);
        if (!inputEligible)
            ConsumePendingInteractionCancellation(command);
        if (ResolveLightMarkerInteraction(clickedLight, lightMarkerFailureReported_, command) && inputEligible && surfaceInteractive &&
            !assetDragActive && !sourceToolActive) {
            const auto interactionView = MakeViewportInteractionView(viewModel);
            const auto &settings = context.settings.settings;
            EmitInteractionIntent(
                interaction_.Draw({.drawList = drawList,
                                   .origin = layout.origin,
                                   .width = layout.width,
                                   .height = layout.height,
                                   .hovered = surfaceHovered,
                                   .view = interactionView,
                                   .localization = context.localization,
                                   .navigationPreferences = {settings.orbitSensitivity, settings.panSensitivity, settings.invertOrbitY},
                                   .deltaSeconds = ImGui::GetIO().DeltaTime,
                                   .contributedAxis = contributedPick ? std::optional{contributedPick.axis} : std::nullopt,
                                   .depthRange = depthRange}),
                command);
            if (contributedPick && interaction_.IsActive() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                activeContribution_ = contributedPick;
            if (!interaction_.IsActive())
                activeContribution_ = {};
        }
        RenderContributions(drawList, layout);
    }

    void ViewportPanel::RequestViewportExtent(const float width, const float height) const noexcept {
        if (viewportRenderer_ == nullptr)
            return;
        const ImVec2 framebufferScale = ImGui::GetIO().DisplayFramebufferScale;
        const bool renderable = width > 0.0F && height > 0.0F && framebufferScale.x > 0.0F && framebufferScale.y > 0.0F;
        viewportRenderer_->RequestExtent(
            renderable
                ? EditorViewportExtent{
                      .width = static_cast<std::uint32_t>(
                          std::max(1.0F, width * framebufferScale.x)),
                      .height = static_cast<std::uint32_t>(
                          std::max(1.0F, height * framebufferScale.y)),
                  }
                : EditorViewportExtent{});
    }

    void ViewportPanel::DrawViewportSurface(ImDrawList &drawList, const ViewportSurfaceLayout &layout,
                                            const EditorViewportTextureView &textureView, const bool hasRenderedViewport) {
        const auto &[origin, width, height] = layout;

        if (hasRenderedViewport) {
            const auto texture = static_cast<ImTextureID>(textureView.textureId);
            drawList.AddImage(texture, origin, ImVec2(origin.x + width, origin.y + height), ImVec2(textureView.u0, textureView.v0),
                              ImVec2(textureView.u1, textureView.v1));
            return;
        }

        DrawViewportPlaceholder(drawList, origin, {width, height});
    }
}  // namespace Horo::Editor
