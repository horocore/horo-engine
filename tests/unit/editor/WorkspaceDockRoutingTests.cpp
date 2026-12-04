#include "editor/core/workspace/WorkspaceDockLayoutState.h"

#if __has_include("Horo/Editor/WorkspacePanelHost.h") || __has_include("Horo/Editor/WorkspaceLayoutPersistence.h") ||                      \
                                                                       __has_include("Horo/Foundation/Platform.h")
#error "Dock routing depends on workspace host or platform headers."
#endif

#include <catch2/catch_test_macros.hpp>
#include <vector>

namespace Horo::Editor {
    TEST_CASE("Moving an active panel out of a side split restores the remaining full panel", "[editor][workspace][dock]") {
        WorkspaceDockLayoutState layout;
        const WorkspaceDockPlacement split{.area = WorkspaceDockArea::Left, .sideSlot = SideDockSlot::Top};
        const auto opened = ActivateWorkspaceDockPanel(layout, split, "horo.navigation");
        CHECK_FALSE(opened.wasActive);
        CHECK(opened.displacedPanels.empty());
        CHECK(layout.left.mode == WorkspaceDockMode::Split);
        CHECK(layout.left.first == "horo.navigation");
        CHECK(layout.left.second == "horo.hierarchy");
        CHECK(IsWorkspaceDockPanelActiveIn(layout, "horo.navigation", split));

        const auto moved = ActivateWorkspaceDockPanel(layout, {.area = WorkspaceDockArea::Right}, "horo.navigation");
        CHECK(moved.wasActive);
        CHECK(moved.displacedPanels == std::vector<PanelId>{"horo.inspector", "", ""});
        CHECK(layout.left.mode == WorkspaceDockMode::Full);
        CHECK(layout.left.full == "horo.hierarchy");
        CHECK(layout.left.first.empty());
        CHECK(layout.left.second.empty());
        CHECK(layout.panelDockAreas.at("horo.navigation") == WorkspaceDockArea::Right);
        CHECK(layout.right.full == "horo.navigation");
    }

    TEST_CASE("Bottom dock closes displaced split slots in geometric order", "[editor][workspace][dock]") {
        WorkspaceDockLayoutState layout;
        const WorkspaceDockPlacement left{.area = WorkspaceDockArea::Bottom, .bottomSlot = BottomDockSlot::Left};
        const WorkspaceDockPlacement right{.area = WorkspaceDockArea::Bottom, .bottomSlot = BottomDockSlot::Right};
        CHECK(ActivateWorkspaceDockPanel(layout, right, "horo.console").displacedPanels.empty());
        CHECK(IsWorkspaceDockPanelActiveIn(layout, "horo.global_dock", left));
        CHECK(IsWorkspaceDockPanelActiveIn(layout, "horo.console", right));

        const auto closed = ActivateWorkspaceDockPanel(layout, right, "");
        CHECK_FALSE(closed.wasActive);
        CHECK(closed.displacedPanels == std::vector<PanelId>{"", "horo.global_dock", "horo.console"});
        CHECK(layout.bottom.mode == WorkspaceDockMode::Full);
        CHECK_FALSE(IsWorkspaceDockPanelActive(layout, "horo.console"));
    }

    TEST_CASE("Workspace activity slot routing keeps side and bottom placements distinct", "[editor][workspace][dock]") {
        const auto left = WorkspaceDockPlacementForSlot({ActivityBarRail::Left, 1, 2});
        REQUIRE(left);
        CHECK(left->area == WorkspaceDockArea::Left);
        CHECK(left->sideSlot == SideDockSlot::Bottom);
        const auto right = WorkspaceDockPlacementForSlot({ActivityBarRail::Right, 2, 0});
        REQUIRE(right);
        CHECK(right->area == WorkspaceDockArea::Bottom);
        CHECK(right->bottomSlot == BottomDockSlot::Right);
        const auto documents = WorkspaceDockPlacementForSlot({ActivityBarRail::DocumentTop, 0, 0});
        REQUIRE(documents);
        CHECK(documents->area == WorkspaceDockArea::Document);
        CHECK_FALSE(WorkspaceDockPlacementForSlot({ActivityBarRail::DocumentTop, 1, 0}));
        CHECK_FALSE(WorkspaceDockPlacementForSlot({ActivityBarRail::Bottom, 0, 0}));
    }
}  // namespace Horo::Editor
