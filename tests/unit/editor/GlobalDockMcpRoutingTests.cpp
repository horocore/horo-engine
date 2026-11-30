#include "Horo/Editor/WorkspaceMcpControls.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPanel.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Opening an MCP audit link selects the built-in dock pane", "[mcp][editor][gui]") {
    using namespace Horo::Editor;

    GlobalDockPanel panel;
    CHECK(panel.ActiveTab() == GlobalDockTab::Assets);
    CHECK_FALSE(panel.FocusMcpAudit({{7, 3, 2}, 0}));
    CHECK(panel.ActiveTab() == GlobalDockTab::Assets);
    REQUIRE(panel.FocusMcpAudit({{7, 3, 2}, 4}));
    CHECK(panel.ActiveTab() == GlobalDockTab::Mcp);
}
