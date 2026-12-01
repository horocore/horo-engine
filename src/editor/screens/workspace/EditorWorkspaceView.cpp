#include "EditorWorkspaceView.h"

#include "EditorWorkspaceActiveDocument.h"
#include "EditorWorkspaceViewCommandData.h"
#include "EditorWorkspaceViewModel.h"
#include "Horo/Editor/EditorIcons.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/GuiScreenHost.h"
#include "Horo/Editor/GuiLiveReload.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "editor/menu/EditorMenuPlatform.h"
#include "editor/source_editor/HoroScriptAuthoringConfig.h"
#include "source/SourceDocumentView.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <imgui_internal.h>

namespace Horo::Editor {
    constexpr float kMenuBarH = 36.0F;
    constexpr float kWorkspaceToolbarH = 36.0F;
    constexpr float kRecoveryBarH = 40.0F;
    constexpr float kActivityBarW = 42.0F;
    constexpr float kMinimumDocumentW = 120.0F;
    constexpr float kMinimumMainH = 100.0F;

    namespace {
        struct AllocationTarget {
            const char *windowId;
            WorkspaceDockArea area;
            ActivityBarSlot appendSlot;
            std::optional<BottomDockSlot> bottomSlot;
            std::optional<SideDockSlot> sideSlot;
            ImVec2 hitPos;
            ImVec2 hitSize;
            ImVec2 previewPos;
            ImVec2 previewSize;
            bool preserveActivitySlotWithinArea = false;
        };

        [[nodiscard]] bool SlotBelongsToArea(const ActivityBarSlot &slot, const WorkspaceDockArea area) {
            using enum WorkspaceDockArea;
            switch (area) {
                case Left:
                    return slot.rail == ActivityBarRail::Left && slot.groupIndex < 2;
                case Right:
                    return slot.rail == ActivityBarRail::Right && slot.groupIndex < 2;
                case Bottom:
                    return (slot.rail == ActivityBarRail::Left || slot.rail == ActivityBarRail::Right) && slot.groupIndex == 2;
                case Document:
                    return slot.rail == ActivityBarRail::DocumentTop && slot.groupIndex == 0;
            }
            return false;
        }

        [[nodiscard]] bool IsActivityItemActive(const std::string_view panelId, const EditorWorkspaceViewModel &viewModel) {
            return panelId == viewModel.dockLayout.left.full || panelId == viewModel.dockLayout.right.full ||
                   panelId == viewModel.dockLayout.left.first || panelId == viewModel.dockLayout.left.second ||
                   panelId == viewModel.dockLayout.right.first || panelId == viewModel.dockLayout.right.second ||
                   panelId == viewModel.dockLayout.bottom.first || panelId == viewModel.dockLayout.bottom.second ||
                   panelId == viewModel.dockLayout.bottom.full || panelId == viewModel.dockLayout.activeDocumentPanelId;
        }

        [[nodiscard]] bool IsActiveInBottomSplit(const std::string_view panelId, const EditorWorkspaceViewModel &viewModel) {
            return viewModel.dockLayout.bottom.mode == WorkspaceDockMode::Split &&
                   (panelId == viewModel.dockLayout.bottom.first || panelId == viewModel.dockLayout.bottom.second);
        }

        [[nodiscard]] bool IsActiveInSideSplit(const std::string_view panelId, const EditorWorkspaceViewModel &viewModel) {
            return (viewModel.dockLayout.left.mode == WorkspaceDockMode::Split &&
                    (panelId == viewModel.dockLayout.left.first || panelId == viewModel.dockLayout.left.second)) ||
                   (viewModel.dockLayout.right.mode == WorkspaceDockMode::Split &&
                    (panelId == viewModel.dockLayout.right.first || panelId == viewModel.dockLayout.right.second));
        }

        [[nodiscard]] int ActivityBarAreaIndex(const WorkspaceDockArea area) {
            using enum WorkspaceDockArea;
            switch (area) {
                case Left:
                    return 0;
                case Right:
                    return 1;
                case Bottom:
                    return 2;
                case Document:
                    return 3;
            }
            return 3;
        }

        /** @brief Begins an opaque border-backed workspace surface with shared window styling. */
        void BeginWorkspaceSurface(const char *id, const ImVec2 position, const ImVec2 size, const ImVec2 padding,
                                   const ImGuiWindowFlags flags) {
            ImGui::SetNextWindowPos(position);
            ImGui::SetNextWindowSize(size);
            ImGui::SetNextWindowBgAlpha(1.0F);
            ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::Bg1());
            ImGui::PushStyleColor(ImGuiCol_Border, Theme::Border());
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0F);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
            // Structural docks/rails must not steal explicit document focus when they first appear later in the frame.
            ImGui::Begin(id, nullptr, flags | ImGuiWindowFlags_NoFocusOnAppearing);
        }

        void DrawAllocationTarget(const AllocationTarget &target, const EditorWorkspaceViewModel &viewModel,
                                  EditorWorkspaceViewCommandData &outCommand, const bool panelDragEligible) {
            if (target.hitSize.x <= 0.0F || target.hitSize.y <= 0.0F) {
                return;
            }
            ImGui::SetNextWindowPos(target.hitPos);
            ImGui::SetNextWindowSize(target.hitSize);
            ImGui::SetNextWindowBgAlpha(0.0F);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
            ImGui::Begin(target.windowId, nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNavInputs |
                             ImGuiWindowFlags_NoNavFocus);
            ImGui::SetCursorPos(ImVec2(0.0F, 0.0F));
            ImGui::InvisibleButton("##ActivityPanelAllocationTarget", target.hitSize);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
                ImDrawList *drawList = ImGui::GetWindowDrawList();
                const ImVec2 previewMax(target.previewPos.x + target.previewSize.x, target.previewPos.y + target.previewSize.y);
                drawList->PushClipRectFullScreen();
                drawList->AddRectFilled(target.previewPos, previewMax, Theme::U32(Theme::AccentSoft()), 4.0F);
                drawList->AddRect(ImVec2(target.previewPos.x + 0.5F, target.previewPos.y + 0.5F),
                                  ImVec2(previewMax.x - 0.5F, previewMax.y - 0.5F), Theme::U32(Theme::Accent()), 4.0F, 0, 1.0F);
                drawList->PopClipRect();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload *payload =
                        ImGui::AcceptDragDropPayload("HORO_ACTIVITY_BAR_PANEL", ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
                    payload != nullptr && panelDragEligible) {
                    const std::string_view panelId(static_cast<const char *>(payload->Data));
                    outCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
                    outCommand.targetIndex = static_cast<int>(target.area);
                    outCommand.stringPayload = panelId;
                    if (const std::optional<ActivityBarSlot> currentSlot = viewModel.dockLayout.activityBarLayout.FindSlot(panelId);
                        !target.preserveActivitySlotWithinArea || !currentSlot.has_value() ||
                        !SlotBelongsToArea(*currentSlot, target.area)) {
                        outCommand.activityBarSlot = target.appendSlot;
                    }
                    outCommand.bottomDockSlot = target.bottomSlot;
                    outCommand.sideDockSlot = target.sideSlot;
                }
                ImGui::EndDragDropTarget();
            }
            ImGui::End();
            ImGui::PopStyleVar(3);
        }

        [[nodiscard]] WorkspaceSplitterInteractionResult UpdateSplitters(const EditorWorkspaceView::WorkspaceLayoutGeometry &geo,
                                                                         WorkspaceSplitterInteraction &splitterInteraction,
                                                                         Input::InputRouter &inputRouter,
                                                                         const Input::InputContextToken &workspaceInputContext) {
            std::array<WorkspaceSplitterRegion, 3> splitterRegions{};
            std::size_t splitterRegionCount = 0;
            const auto addSplitterRegion = [&splitterRegions, &splitterRegionCount](const WorkspaceSplitterId id,
                                                                                    const WorkspaceSplitterAxis axis, const ImVec2 &pos,
                                                                                    const ImVec2 &size) {
                splitterRegions[splitterRegionCount++] = WorkspaceSplitterRegion{.id = id,
                                                                                 .axis = axis,
                                                                                 .minX = pos.x,
                                                                                 .minY = pos.y,
                                                                                 .maxX = pos.x + size.x,
                                                                                 .maxY = pos.y + size.y};
            };
            if (geo.hierarchyW > 0.0F) {
                addSplitterRegion(WorkspaceSplitterId::Left, WorkspaceSplitterAxis::Horizontal,
                                  ImVec2(geo.leftActivityW + geo.hierarchyW - 4.0F, geo.curY), ImVec2(8.0F, geo.mainH));
            }
            if (geo.inspectorW > 0.0F) {
                addSplitterRegion(WorkspaceSplitterId::Right, WorkspaceSplitterAxis::Horizontal,
                                  ImVec2(geo.display.x - geo.rightActivityW - geo.inspectorW - 4.0F, geo.curY), ImVec2(8.0F, geo.mainH));
            }
            if (geo.contentH > 0.0F) {
                addSplitterRegion(WorkspaceSplitterId::Bottom, WorkspaceSplitterAxis::Vertical,
                                  ImVec2(geo.leftActivityW, geo.curY + geo.mainH - 4.0F), ImVec2(geo.bottomDockW, 8.0F));
            }

            const Input::RawInputSnapshot &inputSnapshot = inputRouter.Snapshot();
            const bool inputBlocked = ImGui::GetDragDropPayload() != nullptr || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
            const WorkspaceSplitterInteractionResult splitter =
                splitterInteraction.Update(std::span<const WorkspaceSplitterRegion>(splitterRegions.data(), splitterRegionCount),
                                           WorkspaceSplitterPointerInput{.x = inputSnapshot.pointer.x,
                                                                         .y = inputSnapshot.pointer.y,
                                                                         .deltaX = inputSnapshot.pointer.deltaX,
                                                                         .deltaY = inputSnapshot.pointer.deltaY,
                                                                         .primaryClicked =
                                                                             inputSnapshot.State(Input::PointerButton::Primary).pressed &&
                                                                             !inputBlocked,
                                                                         .primaryDown =
                                                                             inputSnapshot.State(Input::PointerButton::Primary).down &&
                                                                             !inputBlocked},
                                           inputRouter, workspaceInputContext);
            if (splitter.axis == WorkspaceSplitterAxis::Horizontal) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            } else if (splitter.axis == WorkspaceSplitterAxis::Vertical) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            }
            return splitter;
        }

        void DrawPanelAllocationTargets(const EditorWorkspaceView::WorkspaceLayoutGeometry &geo, const EditorWorkspaceViewModel &viewModel,
                                        const WorkspacePanelRegistry &panelRegistry, EditorWorkspaceViewCommandData &outCommand,
                                        const bool panelDragEligible) {
            const ImGuiPayload *payload = ImGui::GetDragDropPayload();
            if (payload == nullptr || std::strcmp(payload->DataType, "HORO_ACTIVITY_BAR_PANEL") != 0 || payload->Data == nullptr ||
                payload->DataSize <= 1) {
                return;
            }

            const std::string_view draggedPanelId(static_cast<const char *>(payload->Data));
            if (const bool knownPanel = std::ranges::any_of(panelRegistry.GetAllPanels(),
                                                            [draggedPanelId](const auto &panel) {
                return panel->GetId() == draggedPanelId;
            });
                !knownPanel) {
                return;
            }

            const float retainedBottomH =
                (std::min)((std::max)(0.0F, viewModel.dockLayout.bottomPanelHeight), (std::max)(0.0F, geo.activityBarH - kMinimumMainH));
            const float retainedMainH = (std::max)(0.0F, geo.activityBarH - retainedBottomH);
            const float retainedLeftW =
                (std::min)((std::max)(0.0F, viewModel.dockLayout.leftPanelWidth), (std::max)(0.0F, geo.availableDockW - kMinimumDocumentW));
            const float retainedRightW = (std::min)((std::max)(0.0F, viewModel.dockLayout.rightPanelWidth),
                                                    (std::max)(0.0F, geo.availableDockW - retainedLeftW - kMinimumDocumentW));
            const float retainedDocumentW = (std::max)(0.0F, geo.availableDockW - retainedLeftW - retainedRightW);

            const auto appendIndex = [&viewModel](const ActivityBarRail rail, const std::size_t groupIndex) {
                return viewModel.dockLayout.activityBarLayout.Groups(rail)[groupIndex].items.size();
            };
            const float retainedBottomHalfW = geo.availableDockW * 0.5F;
            const float retainedMainHalfH = retainedMainH * 0.5F;
            const float retainedRightX = geo.display.x - geo.rightActivityW - retainedRightW;
            constexpr float mergeHalfSpan = 8.0F;
            const float actualRightX = geo.display.x - geo.rightActivityW - geo.inspectorW;
            const std::array<AllocationTarget, 10> targets =
                {AllocationTarget{"##ActivityPanelPreviewLeftTop", WorkspaceDockArea::Left,
                                  ActivityBarSlot{ActivityBarRail::Left, 0, appendIndex(ActivityBarRail::Left, 0)}, std::nullopt,
                                  SideDockSlot::Top, ImVec2(geo.leftActivityW, geo.curY), ImVec2(retainedLeftW, retainedMainHalfH),
                                  ImVec2(geo.leftActivityW, geo.curY), ImVec2(retainedLeftW, retainedMainHalfH)},
                 AllocationTarget{"##ActivityPanelPreviewLeftBottom", WorkspaceDockArea::Left,
                                  ActivityBarSlot{ActivityBarRail::Left, 1, appendIndex(ActivityBarRail::Left, 1)}, std::nullopt,
                                  SideDockSlot::Bottom, ImVec2(geo.leftActivityW, geo.curY + retainedMainHalfH),
                                  ImVec2(retainedLeftW, retainedMainH - retainedMainHalfH),
                                  ImVec2(geo.leftActivityW, geo.curY + retainedMainHalfH),
                                  ImVec2(retainedLeftW, retainedMainH - retainedMainHalfH)},
                 AllocationTarget{"##ActivityPanelPreviewDocument", WorkspaceDockArea::Document,
                                  ActivityBarSlot{ActivityBarRail::DocumentTop, 0, appendIndex(ActivityBarRail::DocumentTop, 0)},
                                  std::nullopt, std::nullopt, ImVec2(geo.leftActivityW + retainedLeftW, geo.curY),
                                  ImVec2(retainedDocumentW, retainedMainH), ImVec2(geo.leftActivityW + retainedLeftW, geo.curY),
                                  ImVec2(retainedDocumentW, retainedMainH)},
                 AllocationTarget{"##ActivityPanelPreviewRightTop", WorkspaceDockArea::Right,
                                  ActivityBarSlot{ActivityBarRail::Right, 0, appendIndex(ActivityBarRail::Right, 0)}, std::nullopt,
                                  SideDockSlot::Top, ImVec2(retainedRightX, geo.curY), ImVec2(retainedRightW, retainedMainHalfH),
                                  ImVec2(retainedRightX, geo.curY), ImVec2(retainedRightW, retainedMainHalfH)},
                 AllocationTarget{"##ActivityPanelPreviewRightBottom", WorkspaceDockArea::Right,
                                  ActivityBarSlot{ActivityBarRail::Right, 1, appendIndex(ActivityBarRail::Right, 1)}, std::nullopt,
                                  SideDockSlot::Bottom, ImVec2(retainedRightX, geo.curY + retainedMainHalfH),
                                  ImVec2(retainedRightW, retainedMainH - retainedMainHalfH),
                                  ImVec2(retainedRightX, geo.curY + retainedMainHalfH),
                                  ImVec2(retainedRightW, retainedMainH - retainedMainHalfH)},
                 AllocationTarget{"##ActivityPanelPreviewBottomLeft", WorkspaceDockArea::Bottom,
                                  ActivityBarSlot{ActivityBarRail::Left, 2, appendIndex(ActivityBarRail::Left, 2)}, BottomDockSlot::Left,
                                  std::nullopt, ImVec2(geo.leftActivityW, geo.curY + retainedMainH),
                                  ImVec2(retainedBottomHalfW, retainedBottomH), ImVec2(geo.leftActivityW, geo.curY + retainedMainH),
                                  ImVec2(retainedBottomHalfW, retainedBottomH)},
                 AllocationTarget{"##ActivityPanelPreviewBottomRight", WorkspaceDockArea::Bottom,
                                  ActivityBarSlot{ActivityBarRail::Right, 2, appendIndex(ActivityBarRail::Right, 2)}, BottomDockSlot::Right,
                                  std::nullopt, ImVec2(geo.leftActivityW + retainedBottomHalfW, geo.curY + retainedMainH),
                                  ImVec2(geo.availableDockW - retainedBottomHalfW, retainedBottomH),
                                  ImVec2(geo.leftActivityW + retainedBottomHalfW, geo.curY + retainedMainH),
                                  ImVec2(geo.availableDockW - retainedBottomHalfW, retainedBottomH)},
                 AllocationTarget{"##ActivityPanelMergeLeft", WorkspaceDockArea::Left,
                                  ActivityBarSlot{ActivityBarRail::Left, 0, appendIndex(ActivityBarRail::Left, 0)}, std::nullopt,
                                  std::nullopt, ImVec2(geo.leftActivityW, geo.curY + geo.mainH * 0.5F - mergeHalfSpan),
                                  ImVec2(geo.hierarchyW, mergeHalfSpan * 2.0F), ImVec2(geo.leftActivityW, geo.curY),
                                  ImVec2(geo.hierarchyW, geo.mainH), true},
                 AllocationTarget{"##ActivityPanelMergeRight", WorkspaceDockArea::Right,
                                  ActivityBarSlot{ActivityBarRail::Right, 0, appendIndex(ActivityBarRail::Right, 0)}, std::nullopt,
                                  std::nullopt, ImVec2(actualRightX, geo.curY + geo.mainH * 0.5F - mergeHalfSpan),
                                  ImVec2(geo.inspectorW, mergeHalfSpan * 2.0F), ImVec2(actualRightX, geo.curY),
                                  ImVec2(geo.inspectorW, geo.mainH), true},
                 AllocationTarget{"##ActivityPanelMergeBottom", WorkspaceDockArea::Bottom,
                                  ActivityBarSlot{ActivityBarRail::Left, 2, appendIndex(ActivityBarRail::Left, 2)}, std::nullopt,
                                  std::nullopt, ImVec2(geo.leftActivityW + geo.availableDockW * 0.5F - mergeHalfSpan, geo.curY + geo.mainH),
                                  ImVec2(mergeHalfSpan * 2.0F, geo.contentH), ImVec2(geo.leftActivityW, geo.curY + geo.mainH),
                                  ImVec2(geo.availableDockW, geo.contentH), true}};

            for (const AllocationTarget &target : targets) {
                DrawAllocationTarget(target, viewModel, outCommand, panelDragEligible);
            }
        }

        void HandleSplitterResize(const WorkspaceSplitterInteractionResult &splitter,
                                  const EditorWorkspaceView::WorkspaceLayoutGeometry &geo, const EditorWorkspaceViewModel &viewModel,
                                  EditorWorkspaceViewCommandData &outCommand) {
            if (splitter.delta == 0.0F) {
                return;
            }

            if (splitter.active == WorkspaceSplitterId::Left) {
                outCommand.command = EditorWorkspaceViewCommand::ResizePanel;
                outCommand.targetIndex = 0;
                outCommand.floatPayload =
                    std::max(100.0f, std::min(geo.display.x - geo.leftActivityW - geo.rightActivityW - geo.inspectorW - 100.0f,
                                              viewModel.dockLayout.leftPanelWidth + splitter.delta));
                outCommand.layoutPayload =
                    WorkspaceLayoutSize{.leftWidth = *outCommand.floatPayload,
                                        .leftHeight = geo.mainH,
                                        .rightWidth = geo.inspectorW,
                                        .rightHeight = geo.mainH,
                                        .bottomWidth = geo.bottomDockW,
                                        .bottomHeight = geo.contentH,
                                        .documentWidth = geo.display.x - geo.leftActivityW - *outCommand.floatPayload - geo.inspectorW -
                                                         geo.rightActivityW,
                                        .documentHeight = geo.mainH};
            } else if (splitter.active == WorkspaceSplitterId::Right) {
                outCommand.command = EditorWorkspaceViewCommand::ResizePanel;
                outCommand.targetIndex = 1;
                outCommand.floatPayload =
                    std::max(100.0f, std::min(geo.display.x - geo.leftActivityW - geo.rightActivityW - geo.hierarchyW - 100.0f,
                                              viewModel.dockLayout.rightPanelWidth - splitter.delta));
                outCommand.layoutPayload = WorkspaceLayoutSize{.leftWidth = geo.hierarchyW,
                                                               .leftHeight = geo.mainH,
                                                               .rightWidth = *outCommand.floatPayload,
                                                               .rightHeight = geo.mainH,
                                                               .bottomWidth = geo.bottomDockW,
                                                               .bottomHeight = geo.contentH,
                                                               .documentWidth = geo.display.x - geo.leftActivityW - geo.hierarchyW -
                                                                                *outCommand.floatPayload - geo.rightActivityW,
                                                               .documentHeight = geo.mainH};
            } else if (splitter.active == WorkspaceSplitterId::Bottom) {
                outCommand.command = EditorWorkspaceViewCommand::ResizePanel;
                outCommand.targetIndex = 2;
                outCommand.floatPayload =
                    std::max(100.0f, std::min(geo.activityBarH - 100.0f, viewModel.dockLayout.bottomPanelHeight - splitter.delta));
                const float newMainH = geo.activityBarH - *outCommand.floatPayload;
                outCommand.layoutPayload = WorkspaceLayoutSize{.leftWidth = geo.hierarchyW,
                                                               .leftHeight = newMainH,
                                                               .rightWidth = geo.inspectorW,
                                                               .rightHeight = newMainH,
                                                               .bottomWidth = geo.bottomDockW,
                                                               .bottomHeight = *outCommand.floatPayload,
                                                               .documentWidth = geo.centerW,
                                                               .documentHeight = newMainH};
            }
        }
    }  // namespace

    /** @copydoc EditorWorkspaceView::~EditorWorkspaceView */
    EditorWorkspaceView::~EditorWorkspaceView() = default;

    EditorWorkspaceView::EditorWorkspaceView(const EditorGuiContext &context, const WorkspacePanelRegistry &panelRegistry,
                                             const std::uintptr_t logoTexture, Input::InputRouter &inputRouter,
                                             Input::InputContextToken &workspaceInputContext, Extensions::EditorActivityHost *activityHost,
                                             IEditorGuiRenderer *renderer)
        : m_extensions(context, activityHost, renderer), m_extensionRecovery(context, activityHost ? &activityHost->Registry() : nullptr),
          m_context(context), m_uiCanvasView(context), m_panelRegistry(panelRegistry), m_logoTexture(logoTexture),
          m_inputRouter(inputRouter), m_workspaceInputContext(workspaceInputContext) {}

    bool EditorWorkspaceView::EnsurePanelDragCapture() {
        if (m_panelDragCapture.IsActive()) {
            return true;
        }
        if (!m_inputRouter.Snapshot().State(Input::PointerButton::Primary).down) {
            return false;
        }
        m_panelDragContext =
            m_inputRouter.PushContext(Input::InputContextId{"editor.workspace.panel_drag"}, Input::InputContextKind::EditorToolCapture);
        Result<Input::PointerCaptureToken> captured =
            m_inputRouter.CapturePointer(m_panelDragContext, Input::PointerButton::Primary, *this);
        if (captured.HasError()) {
            m_panelDragContext.Reset();
            return false;
        }
        m_panelDragCapture = std::move(captured).Value();
        return true;
    }

    bool EditorWorkspaceView::PanelDragEligible() const noexcept {
        return m_panelDragCapture.IsActive() && m_inputRouter.IsContextActive(m_panelDragContext);
    }

    /** @copydoc EditorWorkspaceView::DrawActivityPanelDragSource */
    void EditorWorkspaceView::DrawActivityPanelDragSource(const std::string &panelId, const std::shared_ptr<IWorkspacePanel> &panel) {
        if (!ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID))
            return;
        if (EnsurePanelDragCapture()) {
            ImGui::SetDragDropPayload("HORO_ACTIVITY_BAR_PANEL", panelId.c_str(), panelId.size() + 1);
            ImGui::TextUnformatted(panel->GetDisplayName().c_str());
        }
        ImGui::EndDragDropSource();
    }

    void EditorWorkspaceView::OnInputCaptureCancelled(Input::CaptureCancellationReason) noexcept {
        m_uiCanvasView.CancelGesture();
        m_panelDragCapture.Release();
        m_panelDragContext.Reset();
        m_panelDragCandidateId.clear();
    }

    /** @copydoc EditorWorkspaceView::CalculateWorkspaceGeometry */
    EditorWorkspaceView::WorkspaceLayoutGeometry EditorWorkspaceView::CalculateWorkspaceGeometry(const EditorWorkspaceViewModel &viewModel,
                                                                                                 const ImVec2 &display,
                                                                                                 const float activityBarH,
                                                                                                 const float curY) const {
        const bool bottomDockActive = m_extensions.HasDrawer(Extensions::EditorActivitySide::Bottom) ||
                                      (viewModel.dockLayout.bottom.mode == WorkspaceDockMode::Full
                                           ? !viewModel.dockLayout.bottom.full.empty()
                                           : !viewModel.dockLayout.bottom.first.empty() || !viewModel.dockLayout.bottom.second.empty());
        const float contentH =
            !bottomDockActive ? 0.0F
                              : (std::max)(0.0F, (std::min)(viewModel.dockLayout.bottomPanelHeight, (std::max)(0.0F, activityBarH - kMinimumMainH)));

        // Main row height (Hierarchy, Viewport, Inspector)
        const float mainH = (std::max)(0.0F, activityBarH - contentH);

        constexpr float leftActivityW = kActivityBarW;
        constexpr float rightActivityW = kActivityBarW;
        const float availableDockW = (std::max)(0.0F, display.x - leftActivityW - rightActivityW);
        const bool leftDockActive = viewModel.dockLayout.left.mode == WorkspaceDockMode::Full
                                        ? !viewModel.dockLayout.left.full.empty()
                                        : !viewModel.dockLayout.left.first.empty() || !viewModel.dockLayout.left.second.empty();
        const bool rightDockActive = viewModel.dockLayout.right.mode == WorkspaceDockMode::Full
                                         ? !viewModel.dockLayout.right.full.empty()
                                         : !viewModel.dockLayout.right.first.empty() || !viewModel.dockLayout.right.second.empty();
        float hierarchyW = (leftDockActive || m_extensions.HasDrawer(Extensions::EditorActivitySide::Left))
                               ? (std::max)(0.0F, viewModel.dockLayout.leftPanelWidth)
                               : 0.0F;
        float inspectorW = (rightDockActive || m_extensions.HasDrawer(Extensions::EditorActivitySide::Right))
                               ? (std::max)(0.0F, viewModel.dockLayout.rightPanelWidth)
                               : 0.0F;

        hierarchyW = (std::min)(hierarchyW, (std::max)(0.0F, availableDockW - kMinimumDocumentW));
        inspectorW = (std::min)(inspectorW, (std::max)(0.0F, availableDockW - hierarchyW - kMinimumDocumentW));

        const float centerW = (std::max)(0.0F, availableDockW - hierarchyW - inspectorW);
        const float bottomDockW = availableDockW;

        return {
            .display = display,
            .curY = curY,
            .leftActivityW = leftActivityW,
            .rightActivityW = rightActivityW,
            .hierarchyW = hierarchyW,
            .inspectorW = inspectorW,
            .centerW = centerW,
            .bottomDockW = bottomDockW,
            .availableDockW = availableDockW,
            .mainH = mainH,
            .contentH = contentH,
            .activityBarH = activityBarH,
        };
    }

    void EditorWorkspaceView::Draw(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand,
                                   const GuiContentRegion &contentRegion) {
        outCommand.sourceTextInputOwned = false;
        if (!m_inputRouter.Snapshot().State(Input::PointerButton::Primary).down) {
            m_panelDragCapture.Release();
            m_panelDragContext.Reset();
            m_panelDragCandidateId.clear();
        }
        m_extensions.SetInputAdmitted(m_inputRouter.IsContextActive(m_workspaceInputContext));
        m_extensionRecovery.Draw();
        const ImVec2 display{contentRegion.width, contentRegion.height};

        const float menuH = UsesNativeEditorMenuBar() ? 0.0F : Ui::ScaledLayoutValue(kMenuBarH);
        const float toolbarH = Ui::ScaledLayoutValue(kWorkspaceToolbarH);
        const float recoveryH = viewModel.recoveryAvailable ? kRecoveryBarH : 0.0F;
        const bool pairedRecovery = viewModel.prefabApplyRecovery || viewModel.prefabApplyRecoveryNotice != PrefabApplyRecoveryNotice::None;
        const float pairedRecoveryH = pairedRecovery ? kRecoveryBarH : 0.0F;
        const float externalConflictH = viewModel.sceneExternalConflict ? kRecoveryBarH : 0.0F;
        // The shell has already removed its persistent status-bar height.
        const float activityBarH = (std::max)(0.0F, display.y - menuH - toolbarH - recoveryH - pairedRecoveryH - externalConflictH);

        float curY = 0.0F;

        if (menuH > 0.0F)
            DrawMenuBar(display, viewModel, outCommand);
        if (!m_inputRouter.IsContextActive(m_workspaceInputContext)) {
            outCommand.menuInvocation.reset();
        }
        curY += menuH;
        // Project identity and transport remain in-window when application menus are native.
        DrawWorkspaceToolbar({0.0F, curY}, {display.x, toolbarH}, viewModel, outCommand);
        curY += toolbarH;

        if (viewModel.recoveryAvailable) {
            DrawRecoveryBar(ImVec2(0.0F, curY), ImVec2(display.x, recoveryH), viewModel, false, outCommand);
            curY += recoveryH;
        }
        if (pairedRecovery) {
            DrawRecoveryBar(ImVec2(0.0F, curY), ImVec2(display.x, pairedRecoveryH), viewModel, true, outCommand);
            curY += pairedRecoveryH;
        }
        if (viewModel.sceneExternalConflict) {
            DrawExternalConflictBar(ImVec2(0.0F, curY), ImVec2(display.x, externalConflictH), outCommand);
            curY += externalConflictH;
        }

        const auto geo = CalculateWorkspaceGeometry(viewModel, display, activityBarH, curY);

        const WorkspaceSplitterInteractionResult splitter =
            UpdateSplitters(geo, m_splitterInteraction, m_inputRouter, m_workspaceInputContext);

        // ── Left Activity Bar ───────────────────────────────────────────
        DrawActivityBar(ImVec2(0.0F, curY), ImVec2(geo.leftActivityW, activityBarH), m_panelRegistry, viewModel, outCommand,
                        {WorkspaceDockArea::Left, false, !m_splitterInteraction.OwnsPrimaryPointer()});

        // ── Middle Row and Bottom Dock ──────────────────────────────────
        DrawMiddleAndBottomDocks(geo, viewModel, outCommand);

        // ── Right Activity Bar ──────────────────────────────────────────
        DrawActivityBar(ImVec2(display.x - geo.rightActivityW, curY), ImVec2(geo.rightActivityW, activityBarH), m_panelRegistry, viewModel,
                        outCommand, {WorkspaceDockArea::Right, true, !m_splitterInteraction.OwnsPrimaryPointer()});

        // ── Allocation & merge drop targets ─────────────────────────────
        DrawPanelAllocationTargets(geo, viewModel, m_panelRegistry, outCommand, PanelDragEligible());

        // ── Splitter Resizing ───────────────────────────────────────────
        HandleSplitterResize(splitter, geo, viewModel, outCommand);
    }

    namespace {
        [[nodiscard]] bool IsFallbackMenuItemEnabled(const EditorMenuItem &item, const EditorWorkspaceViewModel &viewModel) {
            using enum EditorMenuAction;
            if (!item.enabledByDefault) {
                return false;
            }
            if (item.action == SaveScene) {
                return viewModel.isDirty;
            }
            if (item.action == Undo) {
                return viewModel.canUndo;
            }
            if (item.action == Redo) {
                return viewModel.canRedo;
            }
            return true;
        }

        void DrawFallbackMenuChildren(const EditorMenuItem &parent, const EditorWorkspaceViewModel &viewModel,
                                      EditorWorkspaceViewCommandData &outCommand, const EditorGuiContext &context) {
            for (const EditorMenuItem &item : parent.children) {
                if (item.kind == EditorMenuItemKind::Separator) {
                    Ui::ContextMenuSeparator();
                    continue;
                }

                const std::string &label = context.localization.Get("editor", item.labelKey);
                if (item.kind == EditorMenuItemKind::Submenu) {
                    if (Ui::BeginContextSubmenu(label.c_str(), context.theme.fonts, item.iconToken)) {
                        DrawFallbackMenuChildren(item, viewModel, outCommand, context);
                        Ui::EndContextSubmenu();
                    }
                    continue;
                }

                const bool enabled = IsFallbackMenuItemEnabled(item, viewModel);
                if (const char *shortcut = item.shortcut.empty() ? nullptr : item.shortcut.data();
                    Ui::ContextMenuItem(label.c_str(), shortcut, context.theme.fonts, Ui::ContextMenuItemTone::Normal, item.iconToken,
                                        enabled)) {
                    outCommand.menuInvocation = EditorMenuInvocation{item.action, item.primitive};
                }
            }
        }

        /** @brief Presents cached project identity without overlapping the transport controls. */
        void DrawProjectIdentity(const EditorWorkspaceViewModel &viewModel, const EditorGuiContext &context) {
            if (viewModel.projectName.empty())
                return;
            const float gap = Ui::ScaledLayoutValue(8);
            const float iconSize = Ui::ScaledLayoutValue(20);
            const float available = ImGui::GetWindowWidth() - ImGui::GetCursorPosX() - Ui::ScaledLayoutValue(140);
            const float width = std::min(ImGui::GetWindowWidth() * 0.25F, available);
            if (width < iconSize + gap)
                return;
            ImGui::SetCursorPosY(0);
            const ImVec2 start = ImGui::GetCursorScreenPos();
            const float height = ImGui::GetWindowHeight();
            ImGui::Dummy({width, height});
            auto *drawList = ImGui::GetWindowDrawList();
            Ui::DrawEditorIcon(drawList, Ui::UiIcon::Folder, {start.x, start.y + (height - iconSize) * 0.5F}, {iconSize, iconSize},
                               Theme::U32(Theme::Accent()));
            const float y = start.y + (height - ImGui::GetTextLineHeight()) * 0.5F;
            ImGui::RenderTextEllipsis(drawList, {start.x + iconSize + gap, y}, {start.x + width, y + ImGui::GetTextLineHeight()},
                                      start.x + width, start.x + width, viewModel.projectName.c_str(), nullptr, nullptr);
            if (ImGui::IsItemHovered())
                Ui::ShowTooltip(viewModel.projectName.c_str(), &context.theme.fonts);
            ImGui::SameLine(0, gap);
        }

        /** @brief Draws stable transport slots from the canonical play lifecycle without selecting a runtime backend. */
        void DrawPlayControls(const float availableRight, const EditorWorkspaceViewModel &viewModel,
                              EditorWorkspaceViewCommandData &outCommand, const EditorGuiContext &context) {
            const bool idle = viewModel.playState == EditorPlayState::Idle || viewModel.playState == EditorPlayState::Failed;
            const bool paused = viewModel.playState == EditorPlayState::Paused;
            const bool playing = viewModel.playState == EditorPlayState::Playing;
            const bool interactive = !viewModel.projectRoot.empty() && (idle || paused || playing);
            const float gap = Ui::ScaledLayoutValue(4);
            const float controlSize = Ui::ScaledLayoutValue(32);
            const float transportWidth = controlSize * 3 + gap * 2;
            const auto label = context.localization.Get("editor", "workspace.play_topology.button");
            const auto metrics = DesignSystem::MetricsFor(Theme::GetActiveTokens(), Ui::ComponentSize::Small);
            float profileWidth{};
            {
                Theme::ScopedTextStyle text(context.theme.fonts.sans, metrics.fontSize, Theme::FontPx::Sans);
                profileWidth = ImGui::CalcTextSize(label.c_str()).x + metrics.paddingX * 2;
            }
            const float firstAvailable = ImGui::GetCursorPosX() + gap;
            const float centeredX = (ImGui::GetWindowWidth() - transportWidth) * 0.5F;
            if (availableRight - firstAvailable < transportWidth)
                return;
            const float x = std::clamp(centeredX, firstAvailable, availableRight - transportWidth);
            const float profileX = availableRight - profileWidth;
            const float controlY = (ImGui::GetWindowHeight() - controlSize) * 0.5F;
            ImGui::SetCursorPos({x, controlY});
            const auto action = [&](const char *id, const Ui::IconButtonGlyph icon, const char *tooltipKey, const bool enabled,
                                    const bool selected, const EditorWorkspaceViewCommand command) {
                ImGui::SetCursorPosY(controlY);
                const auto &tooltip = context.localization.Get("editor", tooltipKey);
                if (Ui::IconButton({.id = id,
                                    .glyph = icon,
                                    .size = {32, 32},
                                    .tooltip = tooltip.c_str(),
                                    .enabled = enabled,
                                    .componentSize = Ui::ComponentSize::Small,
                                    .borderless = true,
                                    .selected = selected}))
                    outCommand.command = command;
            };
            action("workspace_play_toggle", idle ? Ui::IconButtonGlyph::Play : Ui::IconButtonGlyph::Stop,
                   idle ? "web_workspace.toolbar.play" : "workspace.play.stop", interactive, !idle,
                   idle ? EditorWorkspaceViewCommand::StartPlay : EditorWorkspaceViewCommand::StopPlay);
            ImGui::SameLine(0, gap);
            action("workspace_play_pause", paused ? Ui::IconButtonGlyph::Play : Ui::IconButtonGlyph::Pause,
                   paused ? "workspace.play.resume" : "workspace.play.pause", interactive && (playing || paused), paused,
                   paused ? EditorWorkspaceViewCommand::ResumePlay : EditorWorkspaceViewCommand::PausePlay);
            ImGui::SameLine(0, gap);
            action("workspace_play_step", Ui::IconButtonGlyph::Step, "workspace.play.step", interactive && paused, false,
                   EditorWorkspaceViewCommand::StepPlay);
            if (profileX >= x + transportWidth + gap * 3) {
                ImGui::SetCursorPos({profileX, (ImGui::GetWindowHeight() - Ui::ScaledLayoutValue(28)) * 0.5F});
                const auto stableLabel = label + "###workspace_play_profiles";
                if (Ui::Button({.label = stableLabel.c_str(),
                                .size = {0, 28},
                                .variant = Ui::ButtonVariant::Secondary,
                                .enabled = idle,
                                .font = context.theme.fonts.sans,
                                .componentSize = Ui::ComponentSize::Small}))
                    outCommand.command = EditorWorkspaceViewCommand::OpenPlayTopologyProfiles;
            }
        }

        /** @brief Draws the fallback menu model while preserving each dropdown's balanced begin/end lifetime. */
        void DrawFallbackMenus(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand,
                               const EditorGuiContext &context) {
            for (const EditorMenuItem &menu : GetEditorMenuModel().menus) {
                const std::string &label = context.localization.Get("editor", menu.labelKey);
                ImGui::SetCursorPosY(0.0F);
                ImGui::AlignTextToFramePadding();
                if (Ui::BeginMenuDropdown(label.c_str(), context.theme.fonts)) {
                    DrawFallbackMenuChildren(menu, viewModel, outCommand, context);
                    Ui::EndMenuDropdown();
                }
            }
        }
    }  // namespace

    void EditorWorkspaceView::DrawMenuBar(const ImVec2 &display, const EditorWorkspaceViewModel &viewModel,
                                          EditorWorkspaceViewCommandData &outCommand) const {
        const float height = Ui::ScaledLayoutValue(kMenuBarH);
        Theme::ScopedTextStyle text(m_context.theme.fonts.sans, Theme::TextPx::Label(), Theme::FontPx::Sans);
        ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
        ImGui::SetNextWindowSize(ImVec2(display.x, height));
        ImGui::SetNextWindowBgAlpha(1.0F);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::Bg0());
        ImGui::PushStyleColor(ImGuiCol_MenuBarBg, Theme::Bg0());
        ImGui::PushStyleColor(ImGuiCol_Border, Theme::Border());
        ImGui::PushStyleColor(ImGuiCol_PopupBg, Theme::Bg2());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Ui::ScaledLayoutValue(10), 0.0F));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0F, std::max(0.0F, (height - Theme::TextPx::Label()) * 0.5F)));

        ImGui::Begin("##MenuBar", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar);

        if (ImGui::BeginMenuBar()) {
            const float logoExtent = Ui::ScaledLayoutValue(26);
            const ImVec2 logoSize(logoExtent, logoExtent);
            ImGui::SetCursorPosY((height - logoExtent) * 0.5F);
            const ImVec2 logoMin = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##HoroAppLogo", logoSize)) {
                outCommand.menuInvocation = EditorMenuInvocation{EditorMenuAction::OpenProject, std::nullopt};
            }
            if (m_logoTexture != 0) {
                ImGui::GetWindowDrawList()->AddImage(m_logoTexture, logoMin, ImVec2(logoMin.x + logoExtent, logoMin.y + logoExtent));
            } else {
                ImGui::GetWindowDrawList()->AddText(logoMin, Theme::U32(Theme::Accent()), "HORO");
            }

            ImGui::SameLine(0.0F, Ui::ScaledLayoutValue(10));
            DrawFallbackMenus(viewModel, outCommand, m_context);
            ImGui::EndMenuBar();
        }

        const ImVec2 windowPos = ImGui::GetWindowPos();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(windowPos.x, windowPos.y + height - 1.0F),
                                            ImVec2(windowPos.x + display.x, windowPos.y + height - 1.0F), Theme::U32(Theme::Border()));
        ImGui::End();
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(4);
    }

    /** @copydoc EditorWorkspaceView::DrawWorkspaceToolbar */
    void EditorWorkspaceView::DrawWorkspaceToolbar(const ImVec2 &position, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                                                   EditorWorkspaceViewCommandData &outCommand) const {
        const float padding = Ui::ScaledLayoutValue(12);
        ImGui::SetNextWindowPos(position);
        ImGui::SetNextWindowSize(size);
        ImGui::SetNextWindowContentSize({std::max(0.0F, size.x - padding * 2.0F), size.y});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::Bg0());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {padding, 0.0F});
        ImGui::Begin("##WorkspaceToolbar", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoSavedSettings);
        {
            const Theme::ScopedTextStyle text(m_context.theme.fonts.sans, Theme::TextPx::Label(), Theme::FontPx::Sans);
            DrawProjectIdentity(viewModel, m_context);
            DrawPlayControls(size.x - padding, viewModel, outCommand, m_context);
        }
        ImGui::GetWindowDrawList()->AddLine({position.x, position.y + size.y - 1.0F}, {position.x + size.x, position.y + size.y - 1.0F},
                                            Theme::U32(Theme::Border()));
        ImGui::End();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor();
    }

    /** @copydoc EditorWorkspaceView::DrawRecoveryBar */
    void EditorWorkspaceView::DrawRecoveryBar(const ImVec2 &pos, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                                              const bool paired, EditorWorkspaceViewCommandData &outCommand) const {
        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize(size);
        ImGui::SetNextWindowBgAlpha(1.0F);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::Bg2());
        ImGui::PushStyleColor(ImGuiCol_Border, Theme::Warn());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0F);
        ImGui::Begin(paired ? "##PrefabApplyRecoveryBar" : "##SceneRecoveryBar", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoSavedSettings);

        const auto messageKey = !paired                         ? "workspace.recovery.available"
                                : viewModel.prefabApplyRecovery ? "workspace.paired_recovery.available"
                                : viewModel.prefabApplyRecoveryNotice == PrefabApplyRecoveryNotice::Reopen
                                    ? "workspace.paired_recovery.reopen"
                                    : "workspace.paired_recovery.invalid";
        const auto &message = m_context.localization.Get("editor", messageKey);
        constexpr float buttonHeight = 28.0F;
        const float padding = Ui::ScaledLayoutValue(12.0F);
        const float minX = pos.x + padding;
        const float maxX = pos.x + size.x - padding;
        const float buttonY = pos.y + (size.y - buttonHeight) * 0.5F;
        float messageMaxX = maxX;
        const auto drawAction = [&](const char *key, const Ui::ButtonVariant variant) {
            const auto &label = m_context.localization.Get("editor", key);
            const float available = (std::max)(0.0F, messageMaxX - minX);
            const float width = (std::min)(available, ImGui::CalcTextSize(label.c_str()).x + padding * 2.0F);
            if (width <= 0.0F)
                return false;
            const float x = messageMaxX - width;
            messageMaxX = x - Ui::ScaledLayoutValue(8.0F);
            ImGui::SetCursorScreenPos(ImVec2(x, buttonY));
            return Ui::Button({.label = label.c_str(),
                               .size = ImVec2(width, buttonHeight),
                               .variant = variant,
                               .componentSize = Ui::ComponentSize::Small});
        };

        using enum EditorWorkspaceViewCommand;
        if (paired) {
            if (viewModel.prefabApplyRecovery && drawAction("workspace.paired_recovery.review", Ui::ButtonVariant::Primary)) {
                outCommand.command = ReviewPrefabApplyRecovery;
                outCommand.prefabApplyRecovery = viewModel.prefabApplyRecovery;
            }
        } else {
            if (drawAction("workspace.recovery.discard", Ui::ButtonVariant::Secondary))
                outCommand.command = DiscardSceneRecovery;
            if (drawAction("workspace.recovery.restore", Ui::ButtonVariant::Primary))
                outCommand.command = RestoreSceneRecovery;
        }

        if (messageMaxX > minX) {
            ImGui::PushClipRect(ImVec2(minX, pos.y), ImVec2(messageMaxX, pos.y + size.y), true);
            ImGui::SetCursorScreenPos(ImVec2(minX, pos.y + (size.y - ImGui::GetTextLineHeight()) * 0.5F));
            ImGui::TextUnformatted(message.c_str());
            if (ImGui::IsItemHovered() && ImGui::CalcTextSize(message.c_str()).x > messageMaxX - minX)
                Ui::ShowTooltip(message.c_str(), &m_context.theme.fonts);
            ImGui::PopClipRect();
        }

        ImGui::End();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    }

    void EditorWorkspaceView::DrawExternalConflictBar(const ImVec2 &pos, const ImVec2 &size,
                                                      EditorWorkspaceViewCommandData &outCommand) const {
        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize(size);
        ImGui::SetNextWindowBgAlpha(1.0F);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, Theme::Bg2());
        ImGui::PushStyleColor(ImGuiCol_Border, Theme::Warn());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0F, 0.0F));
        ImGui::Begin("##SceneExternalConflictBar", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoSavedSettings);

        const std::string &message = m_context.localization.Get("editor", "workspace.scene_conflict.available");
        const std::string &reload = m_context.localization.Get("editor", "workspace.scene_conflict.reload");
        const std::string &compare = m_context.localization.Get("editor", "workspace.scene_conflict.compare");
        const std::string &overwrite = m_context.localization.Get("editor", "workspace.scene_conflict.overwrite");
        constexpr float actionButtonWidth = 128.0F;
        constexpr float compareButtonWidth = 96.0F;
        constexpr float buttonHeight = 28.0F;
        constexpr float gap = 8.0F;
        const float buttonY = pos.y + (size.y - buttonHeight) * 0.5F;
        const float overwriteX = pos.x + size.x - 12.0F - actionButtonWidth;
        const float reloadX = overwriteX - gap - actionButtonWidth;
        const float compareX = reloadX - gap - compareButtonWidth;
        const float messageMaxX = compareX - 12.0F;

        ImGui::PushClipRect(ImVec2(pos.x + 12.0F, pos.y), ImVec2((std::max)(pos.x + 12.0F, messageMaxX), pos.y + size.y), true);
        ImGui::SetCursorScreenPos(ImVec2(pos.x + 12.0F, pos.y + (size.y - ImGui::GetTextLineHeight()) * 0.5F));
        ImGui::TextUnformatted(message.c_str());
        ImGui::PopClipRect();

        ImGui::SetCursorScreenPos(ImVec2(compareX, buttonY));
        if (Ui::Button(Ui::ButtonProps{
                .label = compare.c_str(),
                .size = ImVec2(compareButtonWidth, buttonHeight),
                .variant = Ui::ButtonVariant::Secondary,
                .componentSize = Ui::ComponentSize::Small,
            })) {
            outCommand.command = EditorWorkspaceViewCommand::CompareExternalScene;
        }
        ImGui::SetCursorScreenPos(ImVec2(reloadX, buttonY));
        if (Ui::Button(Ui::ButtonProps{
                .label = reload.c_str(),
                .size = ImVec2(actionButtonWidth, buttonHeight),
                .variant = Ui::ButtonVariant::Secondary,
                .componentSize = Ui::ComponentSize::Small,
            })) {
            outCommand.command = EditorWorkspaceViewCommand::ReloadExternalScene;
        }
        ImGui::SetCursorScreenPos(ImVec2(overwriteX, buttonY));
        if (Ui::Button(Ui::ButtonProps{
                .label = overwrite.c_str(),
                .size = ImVec2(actionButtonWidth, buttonHeight),
                .variant = Ui::ButtonVariant::Primary,
                .componentSize = Ui::ComponentSize::Small,
            })) {
            outCommand.command = EditorWorkspaceViewCommand::OverwriteExternalScene;
        }

        ImGui::End();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
    }

    void EditorWorkspaceView::DrawDockArea(const WorkspaceDockArea area, const char *windowId, const ImVec2 &pos, const ImVec2 &size,
                                           const std::string_view activePanelId, const EditorWorkspaceViewModel &viewModel,
                                           EditorWorkspaceViewCommandData &outCommand) {
        // A screen transition, minimize, or sufficiently narrow host window can temporarily leave a dock with no
        // drawable area. InvisibleButton requires both dimensions to be non-zero, so defer the dock until layout
        // produces a usable rectangle on a later frame.
        if (!(size.x > 0.0F) || !(size.y > 0.0F)) {
            return;
        }

        const auto &panels = m_panelRegistry.GetAllPanels();

        BeginWorkspaceSurface(windowId, pos, size, {0.0F, 0.0F},
                              ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                  ImGuiWindowFlags_NoSavedSettings);

        std::shared_ptr<IWorkspacePanel> activePanel = nullptr;
        for (const auto &p : panels) {
            if (p->GetId() == activePanelId) {
                activePanel = p;
                break;
            }
        }

        if (!activePanel && area != WorkspaceDockArea::Document) {
            ImGui::End();
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor(2);
            return;
        }

        const char *targetNodeId = "workspace.document";
        if (area == WorkspaceDockArea::Left) {
            targetNodeId = "workspace.left";
        } else if (area == WorkspaceDockArea::Right) {
            targetNodeId = "workspace.right";
        } else if (area == WorkspaceDockArea::Bottom) {
            targetNodeId = "workspace.bottom";
        }
        if (const ImGuiPayload *dragPayload = ImGui::GetDragDropPayload();
            dragPayload != nullptr && dragPayload->IsDataType("HORO_WORKSPACE_PANEL")) {
            constexpr float edgeFraction = 0.22F;
            const float edgeW = size.x * edgeFraction;
            const float edgeH = size.y * edgeFraction;
            using enum WorkspacePanelDropKind;
            if (area != WorkspaceDockArea::Document) {
                DrawWorkspaceDropTarget(targetNodeId, "##DropLeft", pos, ImVec2(edgeW, size.y), SplitLeft, outCommand);
                DrawWorkspaceDropTarget(targetNodeId, "##DropRight", ImVec2(pos.x + size.x - edgeW, pos.y), ImVec2(edgeW, size.y),
                                        SplitRight, outCommand);
                DrawWorkspaceDropTarget(targetNodeId, "##DropTop", ImVec2(pos.x + edgeW, pos.y), ImVec2(size.x - edgeW * 2.0F, edgeH),
                                        SplitTop, outCommand);
                DrawWorkspaceDropTarget(targetNodeId, "##DropBottom", ImVec2(pos.x + edgeW, pos.y + size.y - edgeH),
                                        ImVec2(size.x - edgeW * 2.0F, edgeH), SplitBottom, outCommand);
            }
            DrawWorkspaceDropTarget(targetNodeId, "##DropCenter", ImVec2(pos.x + edgeW, pos.y + edgeH),
                                    ImVec2(size.x - edgeW * 2.0F, size.y - edgeH * 2.0F), TabCenter, outCommand);
        }

        const float tabHeight = DocumentTabHeight(area);
        if (area == WorkspaceDockArea::Document)
            DrawDocumentTabs(viewModel, outCommand);

        ImGui::SetCursorPos(ImVec2(0.0F, 0.0F));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::Bg1());
        ImGui::SetCursorPosY(tabHeight);
        ImGui::BeginChild("##DockContent", ImVec2(0.0F, size.y - tabHeight), false, ImGuiWindowFlags_NoSavedSettings);
        DrawDockContent(area, activePanel, viewModel, outCommand);
        ImGui::EndChild();
        ImGui::PopStyleColor();

        // Preserve panel rearrangement without adding visible host chrome. The
        // panel-owned top tab/title region doubles as the drag initiation area.
        const float dragRegionHeight = tabHeight > 0.0F ? tabHeight : 28.0F * Theme::GetActiveTokens().sizes.uiScale;
        if (const bool pointerInDragRegion = ImGui::IsMouseHoveringRect(pos, ImVec2(pos.x + size.x, pos.y + dragRegionHeight), false);
            activePanel && area != WorkspaceDockArea::Document && !m_splitterInteraction.OwnsPrimaryPointer() && pointerInDragRegion &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            m_panelDragCandidateId.assign(activePanelId);
        const ImGuiPayload *currentPayload = ImGui::GetDragDropPayload();
        if (const bool payloadAllowsPanelDrag = currentPayload == nullptr || currentPayload->IsDataType("HORO_WORKSPACE_PANEL");
            !m_splitterInteraction.OwnsPrimaryPointer() && m_panelDragCandidateId == activePanelId && payloadAllowsPanelDrag &&
            ImGui::IsMouseDragging(ImGuiMouseButton_Left) && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceExtern)) {
            if (EnsurePanelDragCapture()) {
                ImGui::SetDragDropPayload("HORO_WORKSPACE_PANEL", activePanelId.data(), activePanelId.size());
                ImGui::TextUnformatted(activePanelId.data(), activePanelId.data() + activePanelId.size());
            }
            ImGui::EndDragDropSource();
        }

        ImGui::End();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
    }

    /** @copydoc EditorWorkspaceView::DrawDocumentTab */
    void EditorWorkspaceView::DrawDocumentTab(const std::string &panelId, EditorWorkspaceViewCommandData &outCommand, const bool active) {
        const auto &panels = m_panelRegistry.GetAllPanels();
        const auto panel = std::ranges::find_if(panels, [&panelId](const auto &candidate) {
            return candidate->GetId() == panelId;
        });
        ImGui::PushID(panelId.c_str());
        const char *title =
            panel == panels.end() ? panelId.c_str() : m_context.localization.Get("editor", (*panel)->GetDisplayName()).c_str();
        if (const auto action =
                Ui::DocumentTabButton("document", title, m_context.localization.Get("editor", "workspace.documents.close").c_str(), active,
                                      m_context.theme.fonts, panelId != "horo.viewport");
            action != Ui::DocumentTabAction::None) {
            outCommand.command = action == Ui::DocumentTabAction::Close ? EditorWorkspaceViewCommand::CloseWorkspacePanel
                                                                        : EditorWorkspaceViewCommand::ChangeActivePanel;
            outCommand.targetIndex = 3;
            outCommand.stringPayload = panelId;
        }
        if (panel != panels.end())
            DrawActivityPanelDragSource(panelId, *panel);
        ImGui::SameLine();
        ImGui::PopID();
    }

    void EditorWorkspaceView::DrawDocumentTabs(const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand) {
        const TabStackNode *stack = viewModel.workspacePanelHost.Layout().FindTabStack("workspace.document");
        if (stack == nullptr)
            return;

        const auto &tokens = Theme::GetActiveTokens();
        const float height = DocumentTabHeight(WorkspaceDockArea::Document);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::Bg0());
        ImGui::BeginChild("##DocumentTabStrip", {0.0F, height}, false, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollbar);
        ImGui::SetCursorPos({tokens.spacing.sidebarPaddingX, 0.0F});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0F, 0.0F));
        for (const std::string &panelId : stack->tabs)
            DrawDocumentTab(panelId, outCommand, !viewModel.workspacePanelHost.ActiveDocument().has_value() && stack->activeTab == panelId);
        DrawWorkspaceDocumentTabs(viewModel, outCommand);
        ImGui::PopStyleVar();
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }

    /** @copydoc EditorWorkspaceView::DrawWorkspaceDocumentTabs */
    void EditorWorkspaceView::DrawWorkspaceDocumentTabs(const EditorWorkspaceViewModel &viewModel,
                                                        EditorWorkspaceViewCommandData &outCommand) {
        const auto tabs = viewModel.workspacePanelHost.DocumentTabs();
        const auto active = viewModel.workspacePanelHost.ActiveDocument();
        for (std::size_t index = 0; index < tabs.size(); ++index) {
            const auto &tab = tabs[index];
            const auto instance = tab.identity.instance;
            const std::string id = std::to_string(instance.Value());
            ImGui::PushID(id.c_str());
            const std::string &path = tab.identity.key.source.Value();
            const auto separator = path.rfind('/');
            const std::string title = path.substr(separator == std::string::npos ? 0 : separator + 1) + (tab.dirty ? " *" : "");
            if (const auto action = Ui::DocumentTabButton("document", title.c_str(),
                                                          m_context.localization.Get("editor", "workspace.documents.close").c_str(),
                                                          active == instance, m_context.theme.fonts);
                action != Ui::DocumentTabAction::None) {
                outCommand.command = action == Ui::DocumentTabAction::Close ? EditorWorkspaceViewCommand::CloseWorkspaceDocument
                                                                            : EditorWorkspaceViewCommand::FocusWorkspaceDocument;
                outCommand.documentInstance = instance;
            }
            if (ImGui::IsItemHovered())
                Ui::ShowTooltip(path.c_str(), &m_context.theme.fonts);
            if (active == instance && active != m_lastPresentedDocument)
                ImGui::SetScrollHereX(0.5F);
            ImGui::SameLine();
            ImGui::PopID();
        }
        m_lastPresentedDocument = active;
    }

    /** @copydoc EditorWorkspaceView::DrawDockContent */
    void EditorWorkspaceView::DrawDockContent(const WorkspaceDockArea area, const std::shared_ptr<IWorkspacePanel> &panel,
                                              const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand) const {
        const auto prefab = FindActivePrefabDocument(viewModel);
        if (area != WorkspaceDockArea::Document && prefab.document && panel &&
            (panel->GetId() == "horo.hierarchy" || panel->GetId() == "horo.inspector")) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                            m_context.localization.Get("editor", "workspace.prefab_document.source_controls"), Theme::Muted(),
                            m_context.theme.fonts);
            return;
        }
        if (area == WorkspaceDockArea::Document && DrawTerrainDocument(viewModel, outCommand))
            return;
        if (area == WorkspaceDockArea::Document &&
            (DrawUiCanvasDocument(FindActiveUiCanvasDocument(viewModel), outCommand) || DrawPrefabDocument(prefab, viewModel, outCommand) ||
             DrawFocusedSourceDocument(viewModel, outCommand) || DrawNavigationDocument(FindActiveNavigationDocument(viewModel)) ||
             DrawPCGDocument(viewModel, outCommand) || DrawSequenceDocument(FindActiveSequenceDocument(viewModel), outCommand) ||
             DrawBlackboardDocument(FindActiveBlackboardDocument(viewModel), viewModel.assetRegistryRevision, outCommand) ||
             DrawEnvironmentQueryDocument(viewModel, outCommand) || DrawDecisionGraphDocument(viewModel, outCommand))) {
            if (panel)
                panel->OnPresentationHidden(outCommand);
            return;
        }
        if (panel)
            GuiLive::InvokeVirtual<&IWorkspacePanel::DrawPanel>(m_context.theme.liveReload, *panel, ImGui::GetWindowPos(),
                                                                ImGui::GetWindowSize(), viewModel, outCommand, m_context);
    }

    /** @copydoc EditorWorkspaceView::DrawFocusedSourceDocument */
    bool EditorWorkspaceView::DrawFocusedSourceDocument(const EditorWorkspaceViewModel &viewModel,
                                                        EditorWorkspaceViewCommandData &outCommand) const {
        const auto active = viewModel.workspacePanelHost.ActiveDocument();
        const auto tabs = viewModel.workspacePanelHost.DocumentTabs();
        m_sourceSession.Retain(tabs);
        const auto tab = std::ranges::find_if(tabs, [active](const WorkspaceDocumentTab &candidate) {
            return candidate.identity.instance == active;
        });
        if (tab == tabs.end() || tab->identity.key.kind != DocumentKind::Source)
            return DrawSourceDocument(false, nullptr, outCommand);

        const auto index = static_cast<std::size_t>(std::count_if(tabs.begin(), tab, [](const WorkspaceDocumentTab &candidate) {
            return candidate.identity.key.kind == DocumentKind::Source;
        }));
        if (index >= viewModel.sourceDocuments.size() || viewModel.sourceDocuments[index].Revision() == 0)
            return DrawSourceDocument(true, nullptr, outCommand);

        const auto &source = viewModel.sourceDocuments[index];
        const auto identity = source.Identity();
        const auto &path = identity.key.source;
        const auto family = ClassifySourceLanguage(path.Value());
        const auto diagnostics = viewModel.sourceLanguageDiagnostics.find(tab->identity.instance);
        const SourceDocumentViewFrame frame{
            .source = source,
            .editingResult = viewModel.sourceEditingResult,
            .focus = viewModel.sourceLanguageFocus,
            .diagnostics = diagnostics == viewModel.sourceLanguageDiagnostics.end() ? nullptr : diagnostics->second,
            .language = {.completions = viewModel.sourceCompletions,
                         .references = viewModel.sourceReferences,
                         .symbols = viewModel.sourceSymbols,
                         .codeActions = viewModel.sourceCodeActions,
                         .codeActionPreview = viewModel.sourceCodeActionPreview ? &*viewModel.sourceCodeActionPreview : nullptr,
                         .hover = viewModel.sourceLanguageHover ? &*viewModel.sourceLanguageHover : nullptr,
                         .status = viewModel.sourceLanguageStatus ? &*viewModel.sourceLanguageStatus : nullptr,
                         .family = family,
                         .scriptModuleBound = family == SourceLanguage::HoroScript &&
                                              Language::FindScriptModuleSourceBinding(viewModel.sourceScriptBindings, path),
                         .configured = viewModel.sourceLanguageConfigured,
                         .unavailable = viewModel.sourceLanguageUnavailable},
            .instance = tab->identity.instance,
            .history = index < viewModel.sourceHistory.size() ? viewModel.sourceHistory[index] : SourceHistoryState{},
            .dirty = tab->dirty,
            .appliedReview = source.IsCurrent() && source.SharesStateWith(viewModel.appliedReviewSource),
        };
        return DrawSourceDocument(true, &frame, outCommand);
    }

    void EditorWorkspaceView::DrawMiddleAndBottomDocks(const WorkspaceLayoutGeometry &geo, const EditorWorkspaceViewModel &viewModel,
                                                       EditorWorkspaceViewCommandData &outCommand) {
        using enum Horo::Editor::WorkspaceDockArea;
        float curX = geo.leftActivityW;

        // Left Dock
        if (geo.hierarchyW > 0.0F) {
            if (m_extensions.HasDrawer(Extensions::EditorActivitySide::Left)) {
                m_extensions.DrawDrawer(Extensions::EditorActivitySide::Left, {curX, geo.curY}, {geo.hierarchyW, geo.mainH});
            } else if (viewModel.dockLayout.left.mode == WorkspaceDockMode::Full) {
                DrawDockArea(WorkspaceDockArea::Left, "##DockLeft", ImVec2(curX, geo.curY), ImVec2(geo.hierarchyW, geo.mainH),
                             viewModel.dockLayout.left.full, viewModel, outCommand);
            } else {
                const float halfHeight = geo.mainH * 0.5F;
                DrawDockArea(WorkspaceDockArea::Left, "##DockLeftTop", ImVec2(curX, geo.curY), ImVec2(geo.hierarchyW, halfHeight),
                             viewModel.dockLayout.left.first, viewModel, outCommand);
                DrawDockArea(WorkspaceDockArea::Left, "##DockLeftBottom", ImVec2(curX, geo.curY + halfHeight),
                             ImVec2(geo.hierarchyW, geo.mainH - halfHeight), viewModel.dockLayout.left.second, viewModel, outCommand);
            }
            curX += geo.hierarchyW;
        }

        // Document Dock
        DrawDockArea(WorkspaceDockArea::Document, "##DockDocument", ImVec2(curX, geo.curY), ImVec2(geo.centerW, geo.mainH),
                     viewModel.dockLayout.activeDocumentPanelId, viewModel, outCommand);
        curX += geo.centerW;

        // Right Dock
        if (geo.inspectorW > 0.0F) {
            if (m_extensions.HasDrawer(Extensions::EditorActivitySide::Right)) {
                m_extensions.DrawDrawer(Extensions::EditorActivitySide::Right, {curX, geo.curY}, {geo.inspectorW, geo.mainH});
            } else if (viewModel.dockLayout.right.mode == WorkspaceDockMode::Full) {
                DrawDockArea(WorkspaceDockArea::Right, "##DockRight", ImVec2(curX, geo.curY), ImVec2(geo.inspectorW, geo.mainH),
                             viewModel.dockLayout.right.full, viewModel, outCommand);
            } else {
                const float halfHeight = geo.mainH * 0.5F;
                DrawDockArea(WorkspaceDockArea::Right, "##DockRightTop", ImVec2(curX, geo.curY), ImVec2(geo.inspectorW, halfHeight),
                             viewModel.dockLayout.right.first, viewModel, outCommand);
                DrawDockArea(WorkspaceDockArea::Right, "##DockRightBottom", ImVec2(curX, geo.curY + halfHeight),
                             ImVec2(geo.inspectorW, geo.mainH - halfHeight), viewModel.dockLayout.right.second, viewModel, outCommand);
            }
        }

        DrawBottomDock(geo, viewModel, outCommand);
    }

    /** @copydoc EditorWorkspaceView::DrawBottomDock */
    void EditorWorkspaceView::DrawBottomDock(const WorkspaceLayoutGeometry &geo, const EditorWorkspaceViewModel &viewModel,
                                             EditorWorkspaceViewCommandData &outCommand) {
        // Bottom Dock
        if (geo.contentH > 0.0F) {
            const ImVec2 bottomPos(geo.leftActivityW, geo.curY + geo.mainH);
            if (m_extensions.HasDrawer(Extensions::EditorActivitySide::Bottom)) {
                m_extensions.DrawDrawer(Extensions::EditorActivitySide::Bottom, bottomPos, {geo.bottomDockW, geo.contentH});
            } else if (viewModel.dockLayout.bottom.mode == WorkspaceDockMode::Full) {
                DrawDockArea(WorkspaceDockArea::Bottom, "##DockBottom", bottomPos, ImVec2(geo.bottomDockW, geo.contentH),
                             viewModel.dockLayout.bottom.full, viewModel, outCommand);
            } else {
                const float halfWidth = geo.bottomDockW * 0.5F;
                if (!viewModel.dockLayout.bottom.first.empty()) {
                    DrawDockArea(WorkspaceDockArea::Bottom, "##DockBottomLeft", bottomPos, ImVec2(halfWidth, geo.contentH),
                                 viewModel.dockLayout.bottom.first, viewModel, outCommand);
                }
                if (!viewModel.dockLayout.bottom.second.empty()) {
                    DrawDockArea(WorkspaceDockArea::Bottom, "##DockBottomRight", ImVec2(bottomPos.x + halfWidth, bottomPos.y),
                                 ImVec2(geo.bottomDockW - halfWidth, geo.contentH), viewModel.dockLayout.bottom.second, viewModel,
                                 outCommand);
                }
            }
        }
    }

    void EditorWorkspaceView::DrawWorkspaceDropTarget(const char *targetNodeId, const char *id, const ImVec2 &position, const ImVec2 &size,
                                                      const WorkspacePanelDropKind kind,
                                                      EditorWorkspaceViewCommandData &outCommand) const {
        ImGui::SetCursorScreenPos(position);
        ImGui::PushID(id);
        ImGui::InvisibleButton("##WorkspaceDropTarget", size);
        if (ImGui::IsItemHovered()) {
            ImDrawList *drawList = ImGui::GetWindowDrawList();
            drawList->AddRectFilled(position, ImVec2(position.x + size.x, position.y + size.y), Theme::U32(Theme::AccentSoft()), 4.0F);
            drawList->AddRect(position, ImVec2(position.x + size.x, position.y + size.y), Theme::U32(Theme::Accent()), 1.0F, 0, 2.0F);
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("HORO_WORKSPACE_PANEL");
                payload != nullptr && PanelDragEligible()) {
                outCommand.command = EditorWorkspaceViewCommand::DockWorkspacePanel;
                outCommand.stringPayload =
                    std::string(static_cast<const char *>(payload->Data), static_cast<std::size_t>(payload->DataSize));
                outCommand.workspaceDropTarget = WorkspacePanelDropTarget{targetNodeId, kind};
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::PopID();
    }

    void EditorWorkspaceView::DrawActivityBarGroup(const ActivityBarGroupParams &params, const EditorWorkspaceViewModel &viewModel,
                                                   EditorWorkspaceViewCommandData &outCommand) {
        ImGui::PushClipRect(ImVec2(params.pos.x, params.geometry.contentY + params.groupTop),
                            ImVec2(params.pos.x + params.size.x, params.geometry.contentY + params.groupBottom), true);

        const ActivityBarRail rail = params.options.area == WorkspaceDockArea::Right ? ActivityBarRail::Right : ActivityBarRail::Left;
        float currentY = params.groupTop;

        if (params.group.items.empty()) {
            if (params.draggingActivityItem) {
                DrawActivityDropSlot(ActivityBarSlot{rail, params.groupIndex, 0}, currentY, params.draggingActivityItem, params.geometry,
                                     outCommand);
            }
            ImGui::PopClipRect();
            return;
        }

        auto findPanel = [this](const std::string_view panelId) -> std::shared_ptr<IWorkspacePanel> {
            for (const auto &panel : m_panelRegistry.GetAllPanels()) {
                if (panel->GetId() == panelId) {
                    return panel;
                }
            }
            return {};
        };

        for (std::size_t itemIndex = 0; itemIndex < params.group.items.size(); ++itemIndex) {
            if (DrawActivityDropSlot(ActivityBarSlot{rail, params.groupIndex, itemIndex}, currentY, params.draggingActivityItem,
                                     params.geometry, outCommand)) {
                currentY += params.geometry.cellHeight + params.geometry.cellGap;
            }

            const std::string &panelId = params.group.items[itemIndex];
            const auto panel = findPanel(panelId);
            if (!panel) {
                continue;
            }

            currentY = DrawActivityItem(panelId, currentY, params.geometry, viewModel, outCommand, params.options, panel);
        }

        DrawActivityDropSlot(ActivityBarSlot{rail, params.groupIndex, params.group.items.size()}, currentY, params.draggingActivityItem,
                             params.geometry, outCommand);

        ImGui::PopClipRect();
    }

    namespace {
        /** @brief Captures the current rail's ImGui draw list and computes its bounded cell geometry without submitting controls. */
        EditorWorkspaceView::ActivityBarGeometry MakeActivityBarGeometry(const ImVec2 &pos, const ImVec2 &size) {
            constexpr float border = 1.0F;
            return {.cellX = pos.x + border,
                    .contentY = ImGui::GetWindowPos().y + ImGui::GetWindowContentRegionMin().y,
                    .cellWidth = (std::max)(0.0F, (std::max)(0.0F, size.x) - 2.0F * border),
                    .cellHeight = 30.0F,
                    .cellGap = 2.0F,
                    .drawList = ImGui::GetWindowDrawList()};
        }
    }  // namespace

    /** @copydoc EditorWorkspaceView::DrawCombinedActivityBarGroup */
    void EditorWorkspaceView::DrawCombinedActivityBarGroup(const ActivityBarGroupParams &params, const EditorWorkspaceViewModel &viewModel,
                                                           EditorWorkspaceViewCommandData &outCommand) {
        DrawActivityBarGroup(params, viewModel, outCommand);
        const auto &geometry = params.geometry;
        const float cellStride = geometry.cellHeight + geometry.cellGap;
        if (m_extensions.DrawItems(params.options.indicatorOnRight, params.groupIndex,
                                   {geometry.cellX,
                                    geometry.contentY + params.groupTop + static_cast<float>(params.group.items.size()) * cellStride},
                                   geometry.cellWidth, geometry.contentY + params.groupBottom)) {
            outCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
            const auto destination = m_extensions.TakeNativePanelClear();
            outCommand.targetIndex = destination ? static_cast<int>(*destination) : ActivityBarAreaIndex(params.options.area);
            outCommand.stringPayload = std::string{};
        }
    }

    void EditorWorkspaceView::DrawActivityBar(const ImVec2 &pos, const ImVec2 &size, const WorkspacePanelRegistry &,
                                              const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand,
                                              const ActivityBarOptions options) {
        const char *windowId = options.indicatorOnRight ? "##ActivityRight" : "##ActivityLeft";
        BeginWorkspaceSurface(windowId, pos, size, {0.0F, 6.0F},
                              ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);

        const auto geometry = MakeActivityBarGeometry(pos, size);
        const ImVec2 contentMin = ImGui::GetWindowContentRegionMin();
        const auto &groups =
            viewModel.dockLayout.activityBarLayout.Groups(options.area == WorkspaceDockArea::Right ? ActivityBarRail::Right : ActivityBarRail::Left);
        const auto *dragPayload = ImGui::GetDragDropPayload();
        const bool draggingActivityItem = dragPayload && dragPayload->IsDataType("HORO_ACTIVITY_BAR_PANEL");
        const bool draggingExtensionItem = dragPayload && dragPayload->IsDataType("HORO_EXTENSION_ACTIVITY");

        constexpr float activityBarBottomPadding = 6.0F;
        const float usableHeight = (std::max)(0.0F, size.y - contentMin.y - activityBarBottomPadding);
        const float cellStride = geometry.cellHeight + geometry.cellGap;
        const auto groupExtent = [this, cellStride, draggingActivityItem, draggingExtensionItem, &options,
                                  &geometry](const ActivityBarGroup &group, const std::size_t index) {
            const std::size_t slotCount = group.items.size() + (draggingActivityItem || draggingExtensionItem ? 1U : 0U) +
                                          m_extensions.Count(options.indicatorOnRight, index);
            return slotCount == 0U ? 0.0F : static_cast<float>(slotCount) * cellStride - geometry.cellGap;
        };

        float topGroupY = 0.0F;
        for (std::size_t groupIndex = 0; groupIndex < groups.size(); ++groupIndex) {
            const float extent = groupExtent(groups[groupIndex], groupIndex);
            const bool bottomAnchored = groupIndex + 1U == groups.size();
            const float groupTop = bottomAnchored ? (std::max)(topGroupY, usableHeight - extent) : topGroupY;
            const float groupBottom = (std::min)(usableHeight, groupTop + extent);
            DrawCombinedActivityBarGroup(ActivityBarGroupParams{.groupIndex = groupIndex,
                                                                .group = groups[groupIndex],
                                                                .groupTop = groupTop,
                                                                .groupBottom = groupBottom,
                                                                .pos = pos,
                                                                .size = size,
                                                                .geometry = geometry,
                                                                .options = options,
                                                                .draggingActivityItem = draggingActivityItem},
                                         viewModel, outCommand);
            if (!bottomAnchored) {
                topGroupY = groupBottom + (extent > 0.0F ? geometry.cellGap : 0.0F);
            }
        }

        ImGui::End();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
    }

    bool EditorWorkspaceView::DrawActivityDropSlot(const ActivityBarSlot slot, const float y, const bool draggingActivityItem,
                                                   const ActivityBarGeometry &geometry, EditorWorkspaceViewCommandData &outCommand) const {
        if (!draggingActivityItem) {
            return false;
        }

        ImGui::SetCursorScreenPos(ImVec2(geometry.cellX, geometry.contentY + y));
        ImGui::PushID(static_cast<int>(slot.groupIndex * 1000 + slot.itemIndex));
        ImGui::InvisibleButton("##ActivityInsertSlot", ImVec2(geometry.cellWidth, geometry.cellHeight));
        const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        const ImVec2 targetMin = ImGui::GetItemRectMin();
        const ImVec2 targetMax = ImGui::GetItemRectMax();
        if (hovered) {
            const ImVec2 placeholderMin(targetMin.x + 0.5F, targetMin.y + 0.5F);
            const ImVec2 placeholderMax(targetMax.x - 0.5F, targetMax.y - 0.5F);
            geometry.drawList->AddRectFilled(placeholderMin, placeholderMax, Theme::U32(Theme::AccentSoft()), 2.0F);
            geometry.drawList->AddRect(placeholderMin, placeholderMax, Theme::U32(Theme::Accent()), 1.0F, 0, 2.0F);
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload *payload =
                    ImGui::AcceptDragDropPayload("HORO_ACTIVITY_BAR_PANEL", ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
                payload != nullptr && PanelDragEligible()) {
                outCommand.command = EditorWorkspaceViewCommand::ReorderActivityBarItem;
                outCommand.stringPayload = static_cast<const char *>(payload->Data);
                outCommand.activityBarSlot = slot;
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::PopID();
        return hovered;
    }

    float EditorWorkspaceView::DrawActivityItem(const std::string &panelId, const float y, const ActivityBarGeometry &geometry,
                                                const EditorWorkspaceViewModel &viewModel, EditorWorkspaceViewCommandData &outCommand,
                                                const ActivityBarOptions options, const std::shared_ptr<IWorkspacePanel> &panel) {
        WorkspaceDockArea panelArea = panel->GetDefaultDockArea();
        if (const auto placement = viewModel.dockLayout.panelDockAreas.find(panelId); placement != viewModel.dockLayout.panelDockAreas.end()) {
            panelArea = placement->second;
        }

        const bool isActive = IsActivityItemActive(panelId, viewModel);
        const bool activeInBottomSplit = IsActiveInBottomSplit(panelId, viewModel);
        const bool activeInSideSplit = IsActiveInSideSplit(panelId, viewModel);
        const ImVec2 itemMin(geometry.cellX, geometry.contentY + y);
        const ImVec2 itemMax(geometry.cellX + geometry.cellWidth, geometry.contentY + y + geometry.cellHeight);
        ImGui::SetCursorScreenPos(itemMin);
        ImGui::PushID(panelId.c_str());
        if (ImGui::InvisibleButton("##ActivityItem", ImVec2(geometry.cellWidth, geometry.cellHeight))) {
            auto extensionSide = Extensions::EditorActivitySide::Left;
            if (panelArea == WorkspaceDockArea::Right)
                extensionSide = Extensions::EditorActivitySide::Right;
            else if (panelArea == WorkspaceDockArea::Bottom)
                extensionSide = Extensions::EditorActivitySide::Bottom;
            m_extensions.Close(extensionSide);
            outCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
            outCommand.targetIndex = ActivityBarAreaIndex(panelArea);
            outCommand.stringPayload = isActive && !activeInBottomSplit && !activeInSideSplit ? std::string{} : panelId;
        }
        if (options.allowDragSources)
            DrawActivityPanelDragSource(panelId, panel);
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();

        if (isActive || hovered) {
            geometry.drawList->AddRectFilled(itemMin, itemMax, Theme::U32(isActive ? Theme::AccentSoft() : Theme::Hover()));
        }
        if (isActive) {
            constexpr float indicatorWidth = 2.0F;
            constexpr float indicatorInset = 3.0F;
            const float indicatorX = options.indicatorOnRight ? itemMax.x - indicatorWidth : itemMin.x;
            geometry.drawList->AddRectFilled(ImVec2(indicatorX, itemMin.y + indicatorInset),
                                             ImVec2(indicatorX + indicatorWidth, itemMax.y - indicatorInset), Theme::U32(Theme::Accent()));
        }
        const ImU32 iconColor = isActive || hovered ? Theme::U32(Theme::Text()) : Theme::U32(Theme::Muted());
        panel->DrawIcon(geometry.drawList, itemMin, ImVec2(geometry.cellWidth, geometry.cellHeight), iconColor);
        return y + geometry.cellHeight + geometry.cellGap;
    }
}  // namespace Horo::Editor
