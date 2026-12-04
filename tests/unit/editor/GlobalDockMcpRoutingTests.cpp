#include "Horo/Editor/WorkspaceMcpControls.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockBuiltInPanes.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Opening an MCP audit link selects the built-in dock pane", "[mcp][editor][gui]") {
    using namespace Horo::Editor;

    auto panel = MakeDefaultGlobalDockPanel();
    CHECK(panel.ActivePaneId() == BuiltInGlobalDockPaneId(GlobalDockTab::Assets));
    CHECK_FALSE(FocusGlobalDockMcpAudit(panel, {{7, 3, 2}, 0}));
    CHECK(panel.ActivePaneId() == BuiltInGlobalDockPaneId(GlobalDockTab::Assets));
    REQUIRE(FocusGlobalDockMcpAudit(panel, {{7, 3, 2}, 4}));
    CHECK(panel.ActivePaneId() == BuiltInGlobalDockPaneId(GlobalDockTab::Mcp));
}
