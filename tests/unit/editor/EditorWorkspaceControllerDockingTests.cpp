#include "EditorWorkspaceControllerFilesystemTestSupport.h"
#include "EditorWorkspaceControllerPolicyTestSupport.h"
#include "Horo/Assets/MeshEditorPayload.h"
#include "Horo/Editor/AgentSceneSelectionSnapshot.h"
#include "Horo/Editor/WorkspaceLayout.h"
#include "editor/core/document/SceneDocumentPersistence.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorRequestValidation.h"

#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <nlohmann/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    namespace Math = Math;
    using TestWorkspaceController = HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController;
    using namespace HoroEditorWorkspaceControllerFilesystemTests;

    TEST_CASE("Chat gets one activity button only when attached and reopens in its moved dock", "[unit][editor][dock]") {
        TestWorkspaceController controller;
        const auto &layout = controller.ViewModel().DockLayout();
        const auto &activities = layout.activityBarLayout;
        REQUIRE_FALSE(activities.FindSlot(LocalAgentWorkspacePanelId));
        CHECK_FALSE(layout.panelDockAreas.contains(LocalAgentWorkspacePanelId));
        const auto initialCount = activities.Groups(ActivityBarRail::Right).front().items.size();

        controller.Controller().EnsureRightPanelActivity(LocalAgentWorkspacePanelId);
        controller.Controller().EnsureRightPanelActivity(LocalAgentWorkspacePanelId);
        CHECK(activities.Groups(ActivityBarRail::Right).front().items.size() == initialCount + 1);
        CHECK((activities.FindSlot(LocalAgentWorkspacePanelId) == ActivityBarSlot{ActivityBarRail::Right, 0, initialCount}));
        CHECK(layout.right.full == "horo.inspector");

        EditorWorkspaceViewCommandData move;
        move.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        move.targetIndex = static_cast<int>(WorkspaceDockArea::Left);
        move.stringPayload = LocalAgentWorkspacePanelId;
        move.activityBarSlot = ActivityBarSlot{ActivityBarRail::Left, 0, 0};
        controller.ProcessCommand(move);
        REQUIRE(layout.left.full == LocalAgentWorkspacePanelId);
        EditorWorkspaceViewCommandData hide;
        hide.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        hide.targetIndex = move.targetIndex;
        hide.stringPayload = std::string{};
        controller.ProcessCommand(hide);
        REQUIRE_FALSE(IsWorkspaceDockPanelActive(layout, LocalAgentWorkspacePanelId));

        controller.Controller().EnsureRightPanelActivity(LocalAgentWorkspacePanelId);
        CHECK(activities.FindSlot(LocalAgentWorkspacePanelId) == move.activityBarSlot);
        EditorWorkspaceViewCommandData reopen;
        controller.Controller().StagePanelActivation(LocalAgentWorkspacePanelId, WorkspaceDockArea::Right, reopen);
        REQUIRE(reopen.targetIndex == move.targetIndex);
        controller.ProcessCommand(reopen);
        CHECK(IsWorkspaceDockPanelActive(layout, LocalAgentWorkspacePanelId));
        CHECK(layout.right.full == "horo.inspector");
        CHECK(layout.activeDocumentPanelId == "horo.viewport");
    }

    TEST_CASE("Chat title drops retain the split location when reopened from a workspace action", "[unit][editor][dock]") {
        TestWorkspaceController controller;
        auto &workspace = controller.Controller();
        const auto &layout = controller.ViewModel().DockLayout();
        workspace.EnsureRightPanelActivity(LocalAgentWorkspacePanelId);
        EditorWorkspaceViewCommandData open;
        workspace.StagePanelActivation(LocalAgentWorkspacePanelId, WorkspaceDockArea::Right, open);
        controller.ProcessCommand(open);
        REQUIRE(IsWorkspaceDockPanelActive(layout, LocalAgentWorkspacePanelId));

        EditorWorkspaceViewCommandData drop;
        drop.command = EditorWorkspaceViewCommand::DockWorkspacePanel;
        drop.stringPayload = LocalAgentWorkspacePanelId;
        WorkspaceDockPlacement expected;
        std::string neighbor;
        SECTION("lower left side") {
            drop.workspaceDropTarget = WorkspacePanelDropTarget{"workspace.left", WorkspacePanelDropKind::SplitBottom};
            expected = {.area = WorkspaceDockArea::Left, .sideSlot = SideDockSlot::Bottom};
            neighbor = "horo.hierarchy";
        }
        SECTION("right half of the bottom dock") {
            drop.workspaceDropTarget = WorkspacePanelDropTarget{"workspace.bottom", WorkspacePanelDropKind::SplitRight};
            expected = {.area = WorkspaceDockArea::Bottom, .bottomSlot = BottomDockSlot::Right};
            neighbor = "horo.global_dock";
        }
        controller.ProcessCommand(drop);
        REQUIRE(IsWorkspaceDockPanelActiveIn(layout, LocalAgentWorkspacePanelId, expected));
        const auto slot = layout.activityBarLayout.FindSlot(LocalAgentWorkspacePanelId);
        REQUIRE(slot);
        CHECK(WorkspaceDockPlacementForSlot(*slot) == expected);

        EditorWorkspaceViewCommandData expand;
        expand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        expand.targetIndex = static_cast<int>(expected.area);
        expand.stringPayload = neighbor;
        controller.ProcessCommand(expand);
        REQUIRE_FALSE(IsWorkspaceDockPanelActive(layout, LocalAgentWorkspacePanelId));
        EditorWorkspaceViewCommandData reopen;
        workspace.StagePanelActivation(LocalAgentWorkspacePanelId, WorkspaceDockArea::Right, reopen);
        controller.ProcessCommand(reopen);
        CHECK(IsWorkspaceDockPanelActiveIn(layout, LocalAgentWorkspacePanelId, expected));
        CHECK(IsWorkspaceDockPanelActive(layout, neighbor));
        CHECK(layout.activeDocumentPanelId == "horo.viewport");
    }

    TEST_CASE("Document tabs open activate and close while Viewport stays pinned", "[unit][editor][documents]") {
        TestWorkspaceController controller;
        EditorWorkspaceViewCommandData open;
        open.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        open.targetIndex = 3;
        open.stringPayload = "horo.game";
        controller.ProcessCommand(open);

        const auto &model = controller.ViewModel();
        const TabStackNode *document = model.Layout().FindTabStack("workspace.document");
        REQUIRE(document != nullptr);
        REQUIRE(document->tabs.size() == 2);
        REQUIRE(model.DockLayout().activeDocumentPanelId == "horo.game");

        EditorWorkspaceViewCommandData close;
        close.command = EditorWorkspaceViewCommand::CloseWorkspacePanel;
        close.stringPayload = "horo.game";
        controller.ProcessCommand(close);
        REQUIRE(document->tabs.size() == 1);
        REQUIRE(model.DockLayout().activeDocumentPanelId == "horo.viewport");

        close.stringPayload = "horo.viewport";
        controller.ProcessCommand(close);
        REQUIRE(document->tabs.size() == 1);
        REQUIRE(document->tabs.front() == "horo.viewport");
        REQUIRE(model.DockLayout().activeDocumentPanelId == "horo.viewport");

        open.stringPayload = "horo.viewport";
        controller.ProcessCommand(open);
        REQUIRE(document->tabs.size() == 1);
        REQUIRE(model.DockLayout().activeDocumentPanelId == "horo.viewport");
    }

    TEST_CASE("Docking a side panel into the center updates visible tabs", "[unit][editor]") {
        TestWorkspaceController controller;
        EditorWorkspaceViewCommandData drop;
        drop.command = EditorWorkspaceViewCommand::DockWorkspacePanel;
        drop.stringPayload = "horo.hierarchy";
        drop.workspaceDropTarget = WorkspacePanelDropTarget{"workspace.document", WorkspacePanelDropKind::TabCenter};
        controller.ProcessCommand(drop);

        const auto &model = controller.ViewModel();
        const TabStackNode *document = model.Layout().FindTabStack("workspace.document");
        REQUIRE(document != nullptr);
        REQUIRE(document->tabs.size() == 2);
        REQUIRE(model.DockLayout().activeDocumentPanelId == "horo.hierarchy");
        REQUIRE(model.DockLayout().left.full.empty());

        drop.workspaceDropTarget->kind = WorkspacePanelDropKind::SplitRight;
        controller.ProcessCommand(drop);
        REQUIRE(document->tabs.size() == 2);
        REQUIRE(model.Layout().FindNode("workspace.document.split.horo.hierarchy") == nullptr);

        drop.workspaceDropTarget = WorkspacePanelDropTarget{"workspace.left", WorkspacePanelDropKind::TabCenter};
        controller.ProcessCommand(drop);
        REQUIRE(document->tabs.size() == 1);
        REQUIRE(model.DockLayout().activeDocumentPanelId == "horo.viewport");
        REQUIRE(model.DockLayout().left.full == "horo.hierarchy");

        drop.workspaceDropTarget = WorkspacePanelDropTarget{"workspace.bottom", WorkspacePanelDropKind::SplitRight};
        controller.ProcessCommand(drop);
        REQUIRE(model.DockLayout().bottom.second == "horo.hierarchy");
        REQUIRE(model.DockLayout().left.full.empty());
    }

    TEST_CASE("Moving An Active Panel Across Areas Updates Its Runtime Placement", "[unit][editor]") {
        TestWorkspaceController controller;
        const auto retained = controller.ViewModel();

        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        command.targetIndex = 2;
        command.stringPayload = "horo.hierarchy";
        command.activityBarSlot = ActivityBarSlot{ActivityBarRail::Left, 2, 1};
        controller.ProcessCommand(command);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().left.full.empty()));
        REQUIRE((viewModel.DockLayout().bottom.full == "horo.hierarchy"));
        REQUIRE((viewModel.DockLayout().panelDockAreas.at("horo.hierarchy") == WorkspaceDockArea::Bottom));
        const auto slot = viewModel.DockLayout().activityBarLayout.FindSlot("horo.hierarchy");
        REQUIRE((slot.has_value()));
        REQUIRE((*slot == ActivityBarSlot{ActivityBarRail::Left, 2, 1}));
        REQUIRE((viewModel.DockLayout().activityBarLayout.ItemAt(ActivityBarRail::Left, 2, 0) == "horo.global_dock"));
        CHECK(retained.DockLayout().left.full == "horo.hierarchy");
        CHECK((retained.DockLayout().activityBarLayout.FindSlot("horo.hierarchy") == ActivityBarSlot{ActivityBarRail::Left, 0, 0}));
    }

    TEST_CASE("Replacing A Target Area Preserves The Displaced Panels Placement", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        command.targetIndex = 2;
        command.stringPayload = "horo.hierarchy";
        controller.ProcessCommand(command);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().bottom.full == "horo.hierarchy"));
        REQUIRE((viewModel.DockLayout().panelDockAreas.at("horo.global_dock") == WorkspaceDockArea::Bottom));
    }

    TEST_CASE("Dropping Into Bottom Right Splits The Full Bottom Dock", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        command.targetIndex = 2;
        command.stringPayload = "horo.inspector";
        command.bottomDockSlot = BottomDockSlot::Right;
        command.activityBarSlot = ActivityBarSlot{ActivityBarRail::Right, 2, 0};
        controller.ProcessCommand(command);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().bottom.mode == WorkspaceDockMode::Split));
        REQUIRE((viewModel.DockLayout().bottom.full.empty()));
        REQUIRE((viewModel.DockLayout().bottom.first == "horo.global_dock"));
        REQUIRE((viewModel.DockLayout().bottom.second == "horo.inspector"));
        REQUIRE((viewModel.DockLayout().activityBarLayout.FindSlot("horo.inspector") == ActivityBarSlot{ActivityBarRail::Right, 2, 0}));
    }

    TEST_CASE("Clicking A Split Panel Expands It To The Full Bottom Dock", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData splitCommand;
        splitCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        splitCommand.targetIndex = 2;
        splitCommand.stringPayload = "horo.inspector";
        splitCommand.bottomDockSlot = BottomDockSlot::Right;
        splitCommand.activityBarSlot = ActivityBarSlot{ActivityBarRail::Right, 2, 0};
        controller.ProcessCommand(splitCommand);

        EditorWorkspaceViewCommandData clickCommand;
        clickCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        clickCommand.targetIndex = 2;
        clickCommand.stringPayload = "horo.inspector";
        controller.ProcessCommand(clickCommand);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().bottom.mode == WorkspaceDockMode::Full));
        REQUIRE((viewModel.DockLayout().bottom.full == "horo.inspector"));
        REQUIRE((viewModel.DockLayout().bottom.first.empty()));
        REQUIRE((viewModel.DockLayout().bottom.second.empty()));
    }

    TEST_CASE("Dropping A Left Rail Icon Into Bottom Right Moves It To The Right Rail", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData fullCommand;
        fullCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        fullCommand.targetIndex = 2;
        fullCommand.stringPayload = "horo.inspector";
        controller.ProcessCommand(fullCommand);

        EditorWorkspaceViewCommandData splitCommand;
        splitCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        splitCommand.targetIndex = 2;
        splitCommand.stringPayload = "horo.hierarchy";
        splitCommand.bottomDockSlot = BottomDockSlot::Right;
        splitCommand.activityBarSlot = ActivityBarSlot{ActivityBarRail::Right, 2, 0};
        controller.ProcessCommand(splitCommand);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().bottom.mode == WorkspaceDockMode::Split));
        REQUIRE((viewModel.DockLayout().bottom.first == "horo.inspector"));
        REQUIRE((viewModel.DockLayout().bottom.second == "horo.hierarchy"));
        REQUIRE((viewModel.DockLayout().activityBarLayout.FindSlot("horo.hierarchy") == ActivityBarSlot{ActivityBarRail::Right, 2, 0}));
    }

    TEST_CASE("Places The Viewport In The Document Top Rail By Default", "[unit][editor]") {
        TestWorkspaceController controller;

        REQUIRE((controller.ViewModel().DockLayout().activityBarLayout.FindSlot("horo.viewport") ==
                 ActivityBarSlot{ActivityBarRail::DocumentTop, 0, 0}));
        REQUIRE((controller.ViewModel().DockLayout().activityBarLayout.FindSlot("horo.input_mapping") ==
                 ActivityBarSlot{ActivityBarRail::Right, 2, 0}));
    }

    TEST_CASE("Dropping Into The Lower Half Splits The Left Dock", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        command.targetIndex = 0;
        command.stringPayload = "horo.inspector";
        command.sideDockSlot = SideDockSlot::Bottom;
        command.activityBarSlot = ActivityBarSlot{ActivityBarRail::Left, 1, 0};
        controller.ProcessCommand(command);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().left.mode == WorkspaceDockMode::Split));
        REQUIRE((viewModel.DockLayout().left.full.empty()));
        REQUIRE((viewModel.DockLayout().left.first == "horo.hierarchy"));
        REQUIRE((viewModel.DockLayout().left.second == "horo.inspector"));
        REQUIRE((viewModel.DockLayout().right.full.empty()));
        REQUIRE((viewModel.DockLayout().activityBarLayout.FindSlot("horo.inspector") == ActivityBarSlot{ActivityBarRail::Left, 1, 0}));
    }

    TEST_CASE("Dropping Into The Lower Half Splits The Right Dock", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        command.targetIndex = 1;
        command.stringPayload = "horo.hierarchy";
        command.sideDockSlot = SideDockSlot::Bottom;
        command.activityBarSlot = ActivityBarSlot{ActivityBarRail::Right, 1, 0};
        controller.ProcessCommand(command);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().right.mode == WorkspaceDockMode::Split));
        REQUIRE((viewModel.DockLayout().right.full.empty()));
        REQUIRE((viewModel.DockLayout().right.first == "horo.inspector"));
        REQUIRE((viewModel.DockLayout().right.second == "horo.hierarchy"));
        REQUIRE((viewModel.DockLayout().left.full.empty()));
        REQUIRE((viewModel.DockLayout().activityBarLayout.FindSlot("horo.hierarchy") == ActivityBarSlot{ActivityBarRail::Right, 1, 0}));
    }

    TEST_CASE("Clicking A Split Side Panel Expands It To The Full Dock", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData splitCommand;
        splitCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        splitCommand.targetIndex = 0;
        splitCommand.stringPayload = "horo.inspector";
        splitCommand.sideDockSlot = SideDockSlot::Bottom;
        splitCommand.activityBarSlot = ActivityBarSlot{ActivityBarRail::Left, 1, 0};
        controller.ProcessCommand(splitCommand);

        EditorWorkspaceViewCommandData clickCommand;
        clickCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        clickCommand.targetIndex = 0;
        clickCommand.stringPayload = "horo.hierarchy";
        controller.ProcessCommand(clickCommand);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().left.mode == WorkspaceDockMode::Full));
        REQUIRE((viewModel.DockLayout().left.full == "horo.hierarchy"));
        REQUIRE((viewModel.DockLayout().left.first.empty()));
        REQUIRE((viewModel.DockLayout().left.second.empty()));
    }

    TEST_CASE("Moving One Half Away Expands The Remaining Side Panel", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData splitCommand;
        splitCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        splitCommand.targetIndex = 0;
        splitCommand.stringPayload = "horo.inspector";
        splitCommand.sideDockSlot = SideDockSlot::Bottom;
        splitCommand.activityBarSlot = ActivityBarSlot{ActivityBarRail::Left, 1, 0};
        controller.ProcessCommand(splitCommand);

        EditorWorkspaceViewCommandData moveCommand;
        moveCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        moveCommand.targetIndex = 1;
        moveCommand.stringPayload = "horo.inspector";
        moveCommand.activityBarSlot = ActivityBarSlot{ActivityBarRail::Right, 0, 0};
        controller.ProcessCommand(moveCommand);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().left.mode == WorkspaceDockMode::Full));
        REQUIRE((viewModel.DockLayout().left.full == "horo.hierarchy"));
        REQUIRE((viewModel.DockLayout().left.first.empty()));
        REQUIRE((viewModel.DockLayout().left.second.empty()));
    }

    TEST_CASE("Reordering An Active Icon Moves Its Panel And Activates A Source Fallback", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData closeFallback;
        closeFallback.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        closeFallback.targetIndex = 2;
        closeFallback.stringPayload = std::string{};
        controller.ProcessCommand(closeFallback);

        EditorWorkspaceViewCommandData placeFallback;
        placeFallback.command = EditorWorkspaceViewCommand::ReorderActivityBarItem;
        placeFallback.stringPayload = "horo.global_dock";
        placeFallback.activityBarSlot = ActivityBarSlot{ActivityBarRail::Left, 0, 1};
        controller.ProcessCommand(placeFallback);

        EditorWorkspaceViewCommandData openBottom;
        openBottom.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        openBottom.targetIndex = 0;
        openBottom.stringPayload = "horo.inspector";
        openBottom.sideDockSlot = SideDockSlot::Bottom;
        openBottom.activityBarSlot = ActivityBarSlot{ActivityBarRail::Left, 1, 0};
        controller.ProcessCommand(openBottom);

        EditorWorkspaceViewCommandData moveActiveIcon;
        moveActiveIcon.command = EditorWorkspaceViewCommand::ReorderActivityBarItem;
        moveActiveIcon.stringPayload = "horo.hierarchy";
        moveActiveIcon.activityBarSlot = ActivityBarSlot{ActivityBarRail::Left, 1, 1};
        controller.ProcessCommand(moveActiveIcon);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().left.mode == WorkspaceDockMode::Split));
        REQUIRE((viewModel.DockLayout().left.first == "horo.global_dock"));
        REQUIRE((viewModel.DockLayout().left.second == "horo.hierarchy"));
        REQUIRE((viewModel.DockLayout().left.second != "horo.inspector"));
        REQUIRE((viewModel.DockLayout().panelDockAreas.at("horo.hierarchy") == WorkspaceDockArea::Left));
        REQUIRE((viewModel.DockLayout().panelDockAreas.at("horo.global_dock") == WorkspaceDockArea::Left));
        REQUIRE((viewModel.DockLayout().activityBarLayout.FindSlot("horo.hierarchy") == ActivityBarSlot{ActivityBarRail::Left, 1, 1}));
    }

    TEST_CASE("Reordering The Only Bottom Icon Does Not Leave A Half Empty Split", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::ReorderActivityBarItem;
        command.stringPayload = "horo.global_dock";
        command.activityBarSlot = ActivityBarSlot{ActivityBarRail::Right, 2, 0};
        controller.ProcessCommand(command);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().bottom.mode == WorkspaceDockMode::Full));
        REQUIRE((viewModel.DockLayout().bottom.full == "horo.global_dock"));
        REQUIRE((viewModel.DockLayout().bottom.first.empty()));
        REQUIRE((viewModel.DockLayout().bottom.second.empty()));
    }

    TEST_CASE("Dropping On A Side Merge Target Expands The Panel Without Moving Its Icon", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData splitCommand;
        splitCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        splitCommand.targetIndex = 0;
        splitCommand.stringPayload = "horo.inspector";
        splitCommand.sideDockSlot = SideDockSlot::Bottom;
        splitCommand.activityBarSlot = ActivityBarSlot{ActivityBarRail::Left, 1, 0};
        controller.ProcessCommand(splitCommand);

        EditorWorkspaceViewCommandData mergeCommand;
        mergeCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        mergeCommand.targetIndex = 0;
        mergeCommand.stringPayload = "horo.hierarchy";
        controller.ProcessCommand(mergeCommand);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().left.mode == WorkspaceDockMode::Full));
        REQUIRE((viewModel.DockLayout().left.full == "horo.hierarchy"));
        REQUIRE((viewModel.DockLayout().left.first.empty()));
        REQUIRE((viewModel.DockLayout().left.second.empty()));
        REQUIRE((viewModel.DockLayout().activityBarLayout.FindSlot("horo.hierarchy") == ActivityBarSlot{ActivityBarRail::Left, 0, 0}));
        REQUIRE((viewModel.DockLayout().activityBarLayout.FindSlot("horo.inspector") == ActivityBarSlot{ActivityBarRail::Left, 1, 0}));

        EditorWorkspaceViewCommandData replaceFullCommand;
        replaceFullCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        replaceFullCommand.targetIndex = 0;
        replaceFullCommand.stringPayload = "horo.inspector";
        controller.ProcessCommand(replaceFullCommand);

        REQUIRE((viewModel.DockLayout().left.mode == WorkspaceDockMode::Full));
        REQUIRE((viewModel.DockLayout().left.full == "horo.inspector"));
        REQUIRE((viewModel.DockLayout().activityBarLayout.FindSlot("horo.inspector") == ActivityBarSlot{ActivityBarRail::Left, 1, 0}));
    }

    TEST_CASE("Dropping On The Bottom Merge Target Preserves Its Activity Group", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData splitCommand;
        splitCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        splitCommand.targetIndex = 2;
        splitCommand.stringPayload = "horo.inspector";
        splitCommand.bottomDockSlot = BottomDockSlot::Right;
        splitCommand.activityBarSlot = ActivityBarSlot{ActivityBarRail::Right, 2, 0};
        controller.ProcessCommand(splitCommand);

        EditorWorkspaceViewCommandData mergeCommand;
        mergeCommand.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        mergeCommand.targetIndex = 2;
        mergeCommand.stringPayload = "horo.global_dock";
        controller.ProcessCommand(mergeCommand);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().bottom.mode == WorkspaceDockMode::Full));
        REQUIRE((viewModel.DockLayout().bottom.full == "horo.global_dock"));
        REQUIRE((viewModel.DockLayout().bottom.first.empty()));
        REQUIRE((viewModel.DockLayout().bottom.second.empty()));
        REQUIRE((viewModel.DockLayout().activityBarLayout.FindSlot("horo.global_dock") == ActivityBarSlot{ActivityBarRail::Left, 2, 0}));
        REQUIRE((viewModel.DockLayout().activityBarLayout.FindSlot("horo.inspector") == ActivityBarSlot{ActivityBarRail::Right, 2, 0}));
    }

    TEST_CASE("Reordering An Active Bottom Panel To The Left Does Not Render It Twice", "[unit][editor]") {
        TestWorkspaceController controller;

        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::ReorderActivityBarItem;
        command.stringPayload = "horo.global_dock";
        command.activityBarSlot = ActivityBarSlot{ActivityBarRail::Left, 1, 0};
        controller.ProcessCommand(command);

        const auto &viewModel = controller.ViewModel();
        REQUIRE((viewModel.DockLayout().left.mode == WorkspaceDockMode::Split));
        REQUIRE((viewModel.DockLayout().left.first == "horo.hierarchy"));
        REQUIRE((viewModel.DockLayout().left.second == "horo.global_dock"));
        REQUIRE((viewModel.DockLayout().bottom.full.empty()));
        REQUIRE((viewModel.DockLayout().bottom.first.empty()));
        REQUIRE((viewModel.DockLayout().bottom.second.empty()));
    }

}  // namespace
