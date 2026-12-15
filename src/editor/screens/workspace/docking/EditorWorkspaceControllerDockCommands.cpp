#include "Horo/Editor/EditorWorkspaceEvents.h"
#include "Horo/Editor/WorkspaceLayout.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Horo::Editor {
    namespace {
        [[nodiscard]] bool TryGetDockArea(const int value, WorkspaceDockArea &area) noexcept {
            using enum WorkspaceDockArea;
            switch (value) {
                case 0:
                    area = Left;
                    return true;
                case 1:
                    area = Right;
                    return true;
                case 2:
                    area = Bottom;
                    return true;
                case 3:
                    area = Document;
                    return true;
                default:
                    return false;
            }
        }

        /** @brief Stages dock activation while retaining independent per-frame observations. */
        void StageRegionActivation(const std::string_view panelId, const WorkspaceDockPlacement &region,
                                   EditorWorkspaceViewCommandData &command) {
            command.command = EditorWorkspaceViewCommand::ChangeActivePanel;
            command.targetIndex = static_cast<int>(region.area);
            command.stringPayload = std::string(panelId);
            command.sideDockSlot = region.sideSlot;
            command.bottomDockSlot = region.bottomSlot;
        }

        [[nodiscard]] EditorWorkspaceViewCommandData MakeRegionActivationCommand(const std::string_view panelId,
                                                                                 const WorkspaceDockPlacement &region) {
            EditorWorkspaceViewCommandData command;
            StageRegionActivation(panelId, region, command);
            return command;
        }

        /** @brief Keeps a title-bar drop and later activity-based reopening in the same dock region. */
        [[nodiscard]] std::optional<ActivityBarSlot> TitleDropActivitySlot(const ActivityBarLayout &activities,
                                                                           const std::string_view panelId,
                                                                           const WorkspaceDockPlacement &target) {
            const auto current = activities.FindSlot(panelId);
            if (!current || target.area == WorkspaceDockArea::Document)
                return {};
            const auto matches = [&](const ActivityBarSlot slot) {
                const auto placement = WorkspaceDockPlacementForSlot(slot);
                return placement && placement->area == target.area && (!target.sideSlot || placement->sideSlot == target.sideSlot) &&
                       (!target.bottomSlot || placement->bottomSlot == target.bottomSlot);
            };
            if (matches(*current))
                return {};
            for (const auto rail : {ActivityBarRail::Left, ActivityBarRail::Right}) {
                const auto &groups = activities.Groups(rail);
                for (std::size_t index = 0; index < groups.size(); ++index) {
                    const ActivityBarSlot slot{rail, index, groups[index].items.size()};
                    if (matches(slot))
                        return slot;
                }
            }
            return {};
        }
    }  // namespace

    bool EditorWorkspaceController::IsPanelActive(const std::string_view panelId) const {
        return IsWorkspaceDockPanelActive(m_viewModel->DockLayout(), panelId);
    }

    /** @copydoc EditorWorkspaceController::EnsureRightPanelActivity */
    void EditorWorkspaceController::EnsureRightPanelActivity(const std::string_view panelId) {
        auto &layout = m_viewModel->DockLayout();
        auto &activities = layout.activityBarLayout;
        const auto index = activities.Groups(ActivityBarRail::Right).front().items.size();
        if (activities.Insert(panelId, {ActivityBarRail::Right, 0, index}).Succeeded())
            layout.panelDockAreas.try_emplace(PanelId{panelId}, WorkspaceDockArea::Right);
    }

    /** @copydoc EditorWorkspaceController::StagePanelActivation */
    void EditorWorkspaceController::StagePanelActivation(const std::string_view panelId, const WorkspaceDockArea fallback,
                                                         EditorWorkspaceViewCommandData &command) const {
        if (command.command != EditorWorkspaceViewCommand::None || IsPanelActive(panelId))
            return;
        const auto slot = m_viewModel->DockLayout().activityBarLayout.FindSlot(panelId);
        const auto region = slot ? WorkspaceDockPlacementForSlot(*slot) : std::nullopt;
        StageRegionActivation(panelId, region.value_or(WorkspaceDockPlacement{.area = fallback}), command);
    }

    void EditorWorkspaceController::SyncPanelHost(const WorkspaceDockArea area, const std::string_view panelId) {
        if (panelId.empty())
            return;
        using enum WorkspaceDockArea;
        const char *stackId{};
        switch (area) {
            case Left:
                stackId = "workspace.left";
                break;
            case Document:
                m_workspacePanelHost->ClearDocumentFocus();
                stackId = "workspace.document";
                break;
            case Right:
                stackId = "workspace.right";
                break;
            case Bottom:
                static_cast<void>(m_workspacePanelHost->ClosePanel(panelId));
                return;
        }
        if (const auto activated = m_workspacePanelHost->SetActiveTab(stackId, panelId); !activated.Succeeded())
            static_cast<void>(m_workspacePanelHost->DockPanel(panelId, stackId, WorkspacePanelHost::DropKind::TabCenter));
    }

    void EditorWorkspaceController::PublishPanelActivation(const WorkspaceDockArea area, const std::string_view panelId,
                                                           const bool panelWasActive, const std::vector<std::string> &displacedPanelIds) {
        for (const std::string &displacedPanelId : displacedPanelIds) {
            if (displacedPanelId.empty() || displacedPanelId == panelId)
                continue;
            LOG_INFO("editor.workspace", "Panel closed: '%s'", displacedPanelId.c_str());
            m_dataBus.Publish(WorkspacePanelClosedEvent{displacedPanelId, area});
        }
        if (!panelWasActive && !panelId.empty()) {
            LOG_INFO("editor.workspace", "Panel opened: '%s'", std::string{panelId}.c_str());
            m_dataBus.Publish(WorkspacePanelOpenedEvent{std::string{panelId}, area});
        }
    }

    void EditorWorkspaceController::MovePanelActivitySlot(const EditorWorkspaceViewCommandData &cmd) {
        if (cmd.stringPayload->empty() || !cmd.activityBarSlot.has_value())
            return;
        if (const auto previousSlot = m_viewModel->DockLayout().activityBarLayout.FindSlot(*cmd.stringPayload); previousSlot.has_value()) {
            const auto result = m_viewModel->DockLayout().activityBarLayout.Move(*cmd.stringPayload, *cmd.activityBarSlot);
            if (const auto resultingSlot = m_viewModel->DockLayout().activityBarLayout.FindSlot(*cmd.stringPayload);
                result.Succeeded() && result.code != ActivityBarLayoutOperationCode::NoOp && resultingSlot.has_value()) {
                m_dataBus.Publish(ActivityBarItemReorderedEvent{*cmd.stringPayload, *previousSlot, *resultingSlot});
            }
        }
    }

    bool EditorWorkspaceController::ProcessActivePanelCommand(const EditorWorkspaceViewCommandData &cmd) {
        if (cmd.command != EditorWorkspaceViewCommand::ChangeActivePanel)
            return false;
        if (!cmd.targetIndex.has_value() || !cmd.stringPayload.has_value())
            return true;

        WorkspaceDockArea area{};
        if (!TryGetDockArea(*cmd.targetIndex, area))
            return true;

        const std::string &panelId = *cmd.stringPayload;
        auto &layout = m_viewModel->DockLayout();
        const WorkspaceDockPlacement placement{.area = area, .sideSlot = cmd.sideDockSlot, .bottomSlot = cmd.bottomDockSlot};
        const auto activation = ActivateWorkspaceDockPanel(layout, placement, panelId);
        SyncPanelHost(area, panelId);
        if (const TabStackNode *document = m_viewModel->Layout().FindTabStack("workspace.document"))
            layout.activeDocumentPanelId = document->activeTab.value_or("");
        PublishPanelActivation(area, panelId, activation.wasActive, activation.displacedPanels);
        MovePanelActivitySlot(cmd);
        return true;
    }

    bool EditorWorkspaceController::ProcessLayoutCommand(const EditorWorkspaceViewCommandData &cmd) {
        if (cmd.command == EditorWorkspaceViewCommand::CloseWorkspacePanel) {
            if (!cmd.stringPayload.has_value())
                return true;
            const std::string panelId = *cmd.stringPayload;
            const TabStackNode *document = m_viewModel->Layout().FindTabStack("workspace.document");
            if (document == nullptr || std::ranges::find(document->tabs, panelId) == document->tabs.end())
                return true;
            if (m_workspacePanelHost->ClosePanel(panelId).Succeeded()) {
                document = m_viewModel->Layout().FindTabStack("workspace.document");
                m_viewModel->DockLayout().activeDocumentPanelId = document->activeTab.value_or("");
                m_dataBus.Publish(WorkspacePanelClosedEvent{panelId, WorkspaceDockArea::Document});
            }
            return true;
        }
        if (cmd.command == EditorWorkspaceViewCommand::ReorderActivityBarItem) {
            ReorderActivityBarItem(cmd);
            return true;
        }
        if (cmd.command == EditorWorkspaceViewCommand::DockWorkspacePanel) {
            DockWorkspacePanel(cmd);
            return true;
        }
        if (cmd.command == EditorWorkspaceViewCommand::ResizePanel) {
            ResizeWorkspacePanel(cmd);
            return true;
        }
        return false;
    }

    void EditorWorkspaceController::ReorderActivityBarItem(const EditorWorkspaceViewCommandData &cmd) {
        if (!cmd.stringPayload.has_value() || !cmd.activityBarSlot.has_value())
            return;
        const std::optional<ActivityBarSlot> previousSlot = m_viewModel->DockLayout().activityBarLayout.FindSlot(*cmd.stringPayload);
        if (!previousSlot.has_value())
            return;

        const std::optional<WorkspaceDockPlacement> previousRegion = WorkspaceDockPlacementForSlot(*previousSlot);
        const std::optional<WorkspaceDockPlacement> targetRegion = WorkspaceDockPlacementForSlot(*cmd.activityBarSlot);
        const bool activePanelChangesRegion = previousRegion.has_value() && targetRegion.has_value() && *previousRegion != *targetRegion &&
                                              IsWorkspaceDockPanelActiveIn(m_viewModel->DockLayout(), *cmd.stringPayload, *previousRegion);
        if (const ActivityBarLayoutOperationResult result =
                m_viewModel->DockLayout().activityBarLayout.Move(*cmd.stringPayload, *cmd.activityBarSlot);
            !result.Succeeded() || result.code == ActivityBarLayoutOperationCode::NoOp) {
            return;
        }
        const std::optional<ActivityBarSlot> resultingSlot = m_viewModel->DockLayout().activityBarLayout.FindSlot(*cmd.stringPayload);
        if (!resultingSlot.has_value())
            return;

        if (activePanelChangesRegion) {
            const std::string sourceFallback{
                m_viewModel->DockLayout().activityBarLayout.ItemAt(previousSlot->rail, previousSlot->groupIndex, 0)};
            ProcessCommand(MakeRegionActivationCommand(*cmd.stringPayload, *targetRegion));
            if (!sourceFallback.empty())
                ProcessCommand(MakeRegionActivationCommand(sourceFallback, *previousRegion));
            NormalizeWorkspaceDockLayout(m_viewModel->DockLayout());
        } else if (targetRegion.has_value()) {
            m_viewModel->DockLayout().panelDockAreas[*cmd.stringPayload] = targetRegion->area;
        }
        m_dataBus.Publish(ActivityBarItemReorderedEvent{*cmd.stringPayload, *previousSlot, *resultingSlot});
    }

    void EditorWorkspaceController::DockWorkspacePanel(const EditorWorkspaceViewCommandData &cmd) {
        using enum WorkspacePanelHost::DropKind;
        if (!cmd.stringPayload.has_value() || !cmd.workspaceDropTarget.has_value())
            return;
        const auto &target = *cmd.workspaceDropTarget;
        WorkspaceDockArea area = WorkspaceDockArea::Document;
        if (target.targetNodeId == "workspace.left")
            area = WorkspaceDockArea::Left;
        else if (target.targetNodeId == "workspace.right")
            area = WorkspaceDockArea::Right;
        else if (target.targetNodeId == "workspace.bottom")
            area = WorkspaceDockArea::Bottom;
        else if (target.targetNodeId != "workspace.document")
            return;
        if (area == WorkspaceDockArea::Document && target.kind != TabCenter)
            return;

        WorkspaceDockPlacement placement{.area = area};
        if (area == WorkspaceDockArea::Bottom && target.kind != TabCenter) {
            placement.bottomSlot = target.kind == SplitLeft || target.kind == SplitTop ? BottomDockSlot::Left : BottomDockSlot::Right;
        } else if (area != WorkspaceDockArea::Document && target.kind != TabCenter) {
            placement.sideSlot = target.kind == SplitTop || target.kind == SplitLeft ? SideDockSlot::Top : SideDockSlot::Bottom;
        }
        auto activation = MakeRegionActivationCommand(*cmd.stringPayload, placement);
        activation.activityBarSlot = TitleDropActivitySlot(m_viewModel->DockLayout().activityBarLayout, *cmd.stringPayload, placement);
        if (ProcessActivePanelCommand(activation))
            m_dataBus.Publish(WorkspacePanelDockedEvent{*cmd.stringPayload, target.targetNodeId, target.kind});
    }

    void EditorWorkspaceController::ResizeWorkspacePanel(const EditorWorkspaceViewCommandData &cmd) {
        if (!cmd.targetIndex.has_value() || !cmd.floatPayload.has_value())
            return;
        WorkspaceDockArea area{};
        if (!TryGetDockArea(*cmd.targetIndex, area))
            return;

        using enum WorkspaceDockArea;
        if (area == Left)
            m_viewModel->DockLayout().leftPanelWidth = *cmd.floatPayload;
        else if (area == Right)
            m_viewModel->DockLayout().rightPanelWidth = *cmd.floatPayload;
        else if (area == Bottom)
            m_viewModel->DockLayout().bottomPanelHeight = *cmd.floatPayload;

        if (cmd.layoutPayload.has_value())
            m_dataBus.Publish(WorkspaceLayoutChangedEvent{area, *cmd.layoutPayload});
    }
}  // namespace Horo::Editor
