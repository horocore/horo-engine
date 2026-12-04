#pragma once

#include "editor/screens/workspace/panels/global_dock/GlobalDockBuiltInPanes.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace Horo::Tests {
    /** @brief Resolves a standard dock pane to the scoped native tab used by ImGui Test Engine.
     * @param tab Built-in pane from the standard registration order.
     * @param scope Window path or wildcard search scope.
     * @return Path using the integer PushID segment of the shared dock tab strip.
     */
    [[nodiscard]] inline std::string GlobalDockTabItemPath(const Editor::GlobalDockTab tab, const std::string_view scope = "//**") {
        const auto &tabs = Editor::DefaultGlobalDockTabs();
        const auto index = std::ranges::find(tabs, tab) - tabs.begin();
        return std::string{scope} + "/$$" + std::to_string(index) + "/##dock_tab";
    }
}  // namespace Horo::Tests
