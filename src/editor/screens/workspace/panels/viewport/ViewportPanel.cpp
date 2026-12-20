#include "ViewportPanel.h"

#include "EditorPlayState.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/PartitionedWorldSnapshot.h"
#include "Horo/Editor/SceneTransactionContext.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "ViewportOverlay.h"
#include "ViewportPlayCaptions.h"
#include "ViewportStreamingPreview.h"
#include "ViewportSurfacePresentation.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/core/workspace/ColliderViewportRequest.h"
#include "editor/renderer/EditorViewportSurface.h"
#include "editor/screens/workspace/EditorWorkspaceActiveDocument.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/terrain/viewport/TerrainViewportTool.h"
#include "editor/screens/workspace/viewport/WorldSourceToolCommand.h"
#include "editor/screens/workspace/world/WorldWorkspacePresentation.h"
#include "navigation/NavigationOverlayLayer.h"
#include "visualizers/light/LightMarkerLayer.h"
#include "visualizers/light/ViewportLightPresentation.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>

namespace Horo::Editor {
    namespace {
        /** @brief Borrows only the immutable source data used during the current viewport draw. */
        WorldSourceViewportTool::View MakeWorldSourceView(const EditorWorkspaceViewModel &view) {
            const auto &world = view.World();
            const auto &binding = world.viewport;
            std::optional<WorldSourceViewportTool::Document> document;
            if (binding.snapshot)
                document = WorldSourceViewportTool::Document{binding.snapshot->fence, binding.snapshot->document.sources};
            return {.document = document,
                    .globalOrigin = binding.globalOrigin,
                    .viewRevision = binding.viewRevision,
                    .viewportCamera = view.viewportCamera,
                    .worldSourceError = world.sourceError,
                    .sceneEditMode = view.playState == EditorPlayState::Idle};
        }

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
                              .primarySelectionParentWorldTransform = view.primarySelectionParentWorldTransform,
                              .primarySnapBounds = view.primarySnapBounds,
                              .snapTargets = view.snapTargets},
                .primarySelection = view.primarySelection,
                .viewportColliders = view.viewportColliders,
                .selectedColliders = view.selectedColliders,
                .physicsContext = view.PhysicsContext(),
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
                command.colliderPayload = std::make_shared<const ColliderViewportRequest>(std::move(collider->request));
                command.command = collider->action == ColliderViewportAction::Select ? EditorWorkspaceViewCommand::SelectPhysicsColliders
                                                                                     : EditorWorkspaceViewCommand::CommitPhysicsColliders;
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

        /** @brief Routes the placement intent through the Scene document's existing preview and commit paths. */
        void EmitViewportAssetDropIntent(ViewportAssetDropIntent intent, EditorWorkspaceViewCommandData &command) {
            if (auto *placement = std::get_if<ViewportAssetPlacement>(&intent)) {
                command = {};
                command.command = placement->action == ViewportAssetPlacement::Action::Deliver
                                      ? EditorWorkspaceViewCommand::InstantiateAsset
                                      : EditorWorkspaceViewCommand::PreviewAssetPlacement;
                command.assetSceneDrop = std::move(placement->request);
            } else if (std::holds_alternative<ViewportCancelAssetPlacement>(intent)) {
                command = {};
                command.command = EditorWorkspaceViewCommand::CancelAssetPlacementPreview;
            }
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

        /** @brief Borrows the authored selection's light for this frame outside isolated prefab stages. */
        const Render::RenderLight *SelectedViewportLight(const EditorWorkspaceViewModel &view, bool prefabActive) {
            if (prefabActive || !view.primarySelection)
                return nullptr;
            const auto selected = std::ranges::find(view.viewportLights, *view.primarySelection, &ViewportLightPresentation::object);
            return selected != view.viewportLights.end() ? &selected->light : nullptr;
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

    /** @copydoc ViewportPanel::ViewportPanel */
    ViewportPanel::ViewportPanel() : IWorkspacePanel(kTextScope), terrainTool_(std::make_unique<TerrainViewportTool>()) {}

    /** @copydoc ViewportPanel::~ViewportPanel */
    ViewportPanel::~ViewportPanel() = default;

    /** @copydoc ViewportPanel::OnAttach */
    void ViewportPanel::OnAttach(PanelContext &context) {
        contributions_ = context.extensionViewport;
        offerAgentViewportReview_ = context.offerAgentViewportReview;
        viewportSurface_ = context.viewportRenderer;
        navigationOverlays_ = context.navigationOverlays;
        navigationLayer_ = navigationOverlays_ ? std::make_unique<NavigationOverlayLayer>() : nullptr;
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
        viewportSurface_ = nullptr;
        gridOverride_.reset();
        navigationOverlays_ = nullptr;
        navigationLayer_.reset();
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
    void ViewportPanel::DrawPanel(const ImVec2 &, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                                  EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        const bool prefabActive = FindActivePrefabDocument(viewModel).document != nullptr;
        const auto *review = prefabActive ? nullptr : viewModel.SceneReview();
        const ViewportSurfaceScope surface{size};
        const auto [surfaceLayout, decision] = surface.BeginContent(review, reviewScroll_, context.theme.fonts, context.localization);
        if (decision) {
            command.command = EditorWorkspaceViewCommand::ResolveAgentSceneReview;
            command.agentSceneReviewDecision = *decision;
        }
        ImDrawList &drawList = *ImGui::GetWindowDrawList();
        const auto &[origin, width, height] = surfaceLayout;

        if (DrawTerrainSource(drawList, surfaceLayout, viewModel, command, context))
            return;
        const bool gridVisible = gridOverride_.value_or(!viewModel.hasViewportBackground && context.settings.settings.gridOverlay);
        const bool hasRenderedViewport =
            DrawBoundViewportSurface(drawList, surfaceLayout, ImGui::GetIO().DisplayFramebufferScale, viewportSurface_,
                                     gridVisible,
                                     viewportSurface_ ? SelectedViewportLight(viewModel, prefabActive) : nullptr);

        if (prefabActive) {
            OnPresentationHidden(command);
            // Source-local controls own this stage. Scene picking, overlays and drag/drop
            // cannot bind its isolated runtime projection to the containing Scene document.
            if (!hasRenderedViewport)
                DrawViewportMissingRendererMessage(origin, {width, height}, context.localization);
            return;
        }

        if (navigationLayer_ && hasRenderedViewport)
            navigationLayer_->Draw(*navigationOverlays_, {.projectRoot = navigationProjectRoot_,
                                                          .scenePath = viewModel.navigationScenePath,
                                                          .camera = viewModel.viewportCamera,
                                                          .origin = origin,
                                                          .size = {width, height},
                                                          .depthRange = viewportSurface_->ClipDepthRange(),
                                                          .fonts = context.theme.fonts,
                                                          .localization = context.localization,
                                                          .dirty = viewModel.isDirty || viewModel.sceneExternalConflict});
        if (activeContribution_ && (!hasRenderedViewport || width <= 0 || height <= 0)) {
            interaction_.CancelContribution();
            ConsumePendingInteractionCancellation(command);
            activeContribution_ = {};
        }
        if (hasRenderedViewport && width > 0.0F && height > 0.0F) {
            const auto depthRange = viewportSurface_->ClipDepthRange();
            DrawInteractiveViewport(drawList, surfaceLayout, viewModel, command, context, depthRange);
            const auto &world = viewModel.World();
            DrawViewportStreamingPreview(drawList, origin, {width, height},
                                         {.binding = world.viewport,
                                          .camera = viewModel.viewportCamera,
                                          .geometry = world.streamingPreview.get(),
                                          .error = world.streamingPreviewError ? &*world.streamingPreviewError : nullptr},
                                         context, depthRange);
            DrawDesktopPlayCaptions(drawList, origin, {width, height}, viewModel, context);
        } else
            EmitInteractionCancellation(interaction_.CancelForUnavailableSurface(), command);

        const ViewportOverlayAction overlay =
            DrawViewportOverlay(origin, {width, height},
                                ViewportOverlayState{.camera = viewModel.viewportCamera,
                                                     .tool = viewModel.activeTransformTool,
                                                     .gridVisible = gridVisible,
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
            gridOverride_ = !gridVisible;
        if (overlay.reviewWithAgent)
            offerAgentViewportReview_(command);
        if (!hasRenderedViewport)
            DrawViewportMissingRendererMessage(origin, {width, height}, context.localization);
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

    /** @copydoc ViewportPanel::ViewportInputEligible */
    bool ViewportPanel::ViewportInputEligible() const noexcept {
        return inputRouter_ != nullptr && workspaceInputContext_ != nullptr &&
               (inputRouter_->IsContextActive(*workspaceInputContext_) ||
                (interaction_.IsActive() && !inputRouter_->HasHigherPriorityContext(Input::InputContextKind::EditorToolCapture)));
    }

    void ViewportPanel::DrawInteractiveViewport(ImDrawList &drawList, const ViewportSurfaceLayout &layout,
                                                const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &command,
                                                const EditorGuiContext &context, const Math::ClipDepthRange depthRange) {
        const bool inputEligible = ViewportInputEligible();
        const auto [surfaceInteractive, surfaceHovered] =
            PrepareViewportSurfaceInput(layout,
                                        {.objectCount = viewModel.objects.size(),
                                         .navigationCapturesPointer = navigationLayer_ && navigationLayer_->CapturesPointer(),
                                         .ownsCapture = interaction_.IsActive(),
                                         .inputEligible = inputEligible},
                                        context.localization);
        if (!surfaceInteractive)
            EmitViewportAssetDropIntent(assetDrop_.CancelPreview(), command);
        const auto tool = static_cast<Extensions::EditorViewportTool>(viewModel.activeTransformTool);
        const bool editable = viewModel.selectedColliders.empty() && ContributionSelectionEditable(viewModel);
        if (CancelUnavailableContribution(tool, editable && inputEligible, command))
            return;
        const auto contributedPick =
            PrepareContributions(layout, tool, editable,
                                 surfaceHovered && !interaction_.IsActive() && ImGui::GetDragDropPayload() == nullptr);
        bool assetDragActive = false;
        if (inputEligible && surfaceInteractive) {
            auto [active, intent] = assetDrop_.Accept(drawList, layout, viewModel.documentRevision, depthRange, context.localization);
            assetDragActive = active;
            EmitViewportAssetDropIntent(std::move(intent), command);
        }
        auto sourceSlot =
            ResolveViewportStatusRow(layout.origin, {layout.width, layout.height}, viewModel.objects.size(), context.localization);
        // Both actions share the status row. Reserve the measured review button before placing Sources.
        if (offerAgentViewportReview_ && viewModel.playState == EditorPlayState::Idle) {
            const auto &tokens = Theme::GetActiveTokens();
            const auto &metrics = DesignSystem::MetricsFor(tokens, DesignSystem::ComponentSize::Small);
            const auto &label = context.localization.Get("editor", "workspace.viewport.review_with_agent");
            const float reserve = ImGui::CalcTextSize(label.c_str()).x + 2 * metrics.paddingX + tokens.spacing.propertyRowGap;
            sourceSlot.actionsPosition.x += reserve;
            sourceSlot.actionsWidth = std::max(0.0F, sourceSlot.actionsWidth - reserve);
        }
        const WorldSourceViewportTool::Frame sourceFrame{.draw = drawList,
                                                         .origin = layout.origin,
                                                         .size = {layout.width, layout.height},
                                                         .view = MakeWorldSourceView(viewModel),
                                                         .toolbar = {sourceSlot.actionsPosition, sourceSlot.actionsWidth,
                                                                     sourceSlot.height},
                                                         .depth = depthRange,
                                                         .eligible = inputEligible && !interaction_.IsActive() && !assetDragActive};
        std::optional<WorldSourceToolCommand> sourceIntent;
        const bool sourceToolActive = worldSourceTool_.Draw(sourceFrame, sourceIntent, context);
        if (sourceIntent) {
            command.worldSource = std::make_shared<const WorldSourceToolCommand>(std::move(*sourceIntent));
            command.command = EditorWorkspaceViewCommand::WorldSourceTool;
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
            EmitInteractionIntent(interaction_.Draw(
                                      {.drawList = drawList,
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

    /** @copydoc ViewportPanel::RequestViewportExtent */
    void ViewportPanel::RequestViewportExtent(const float width, const float height) const noexcept {
        if (viewportSurface_ == nullptr)
            return;
        const auto extent = ResolveViewportSurfaceExtent({width, height}, ImGui::GetIO().DisplayFramebufferScale);
        viewportSurface_->RequestExtent({extent.width, extent.height});
    }
}  // namespace Horo::Editor
