#pragma once

#include "GlobalDockPanel.h"

#include <array>
#include <cstdint>

namespace Horo::Editor {
    class IWorkspaceMcpControls;
    struct WorkspaceMcpAuditReference;

    /** @brief Stable selection for the standard workspace dock composition. */
    enum class GlobalDockTab : std::uint8_t {
        Assets,
        Console,
        BuildOutput,
        Operations,
        Mcp,
        Performance,
        Physics,
        Audio,
        Network,
    };

    inline constexpr std::array kDefaultGlobalDockTabs{
        GlobalDockTab::Assets,      GlobalDockTab::Console, GlobalDockTab::BuildOutput, GlobalDockTab::Operations, GlobalDockTab::Mcp,
        GlobalDockTab::Performance, GlobalDockTab::Physics, GlobalDockTab::Audio,       GlobalDockTab::Network,
    };

    /** @brief Returns the standard workspace's ordered built-in tabs. */
    [[nodiscard]] constexpr const auto &DefaultGlobalDockTabs() noexcept {
        return kDefaultGlobalDockTabs;
    }

    /** @brief Maps a built-in tab to its stable registered identity. @param tab Built-in tab. @return Registered pane ID. */
    [[nodiscard]] std::string_view BuiltInGlobalDockPaneId(GlobalDockTab tab) noexcept;

    /** @brief Builds the standard workspace dock before attachment.
     * @param activeTab Initial built-in tab. @param mcpControls Optional workspace-owned MCP controls.
     * @return The populated dock, ready for additional module registration. */
    [[nodiscard]] GlobalDockPanel MakeDefaultGlobalDockPanel(GlobalDockTab activeTab = GlobalDockTab::Assets,
                                                             IWorkspaceMcpControls *mcpControls = nullptr);

    /** @brief Opens the built-in MCP pane for an exact audit reference.
     * @param dock Workspace dock. @param reference Logged MCP operation. @return Whether navigation succeeded. */
    [[nodiscard]] bool FocusGlobalDockMcpAudit(GlobalDockPanel &dock, const WorkspaceMcpAuditReference &reference);
    /** @brief Opens the built-in Assets pane at a canonical path.
     * @param dock Workspace dock. @param absolutePath Workspace-approved asset path. @return Whether navigation succeeded. */
    [[nodiscard]] bool RevealGlobalDockAsset(GlobalDockPanel &dock, std::string_view absolutePath);
}  // namespace Horo::Editor
