#pragma once

/** @file WorkspaceDockLayoutState.h
 * @brief Dock state and placement rules shared by the workspace host and presentation adapters.
 */

#include "Horo/Editor/ActivityBarLayout.h"
#include "Horo/Foundation/TransparentString.h"
#include "WorkspaceDockPlacement.h"

#include <optional>
#include <string_view>
#include <vector>

namespace Horo::Editor {
    enum class WorkspaceDockMode {
        Full,
        Split
    };

    /** @brief Active full panel or the two split slots in screen order. */
    struct WorkspaceSplitDock final {
        WorkspaceDockMode mode{WorkspaceDockMode::Full};
        PanelId full;
        PanelId first;
        PanelId second;
    };

    /** @brief Workspace dock projection, including the activity rail presentation order. */
    struct WorkspaceDockLayoutState final {
        WorkspaceSplitDock left{.full = "horo.hierarchy"};
        WorkspaceSplitDock right{.full = "horo.inspector"};
        WorkspaceSplitDock bottom{.full = "horo.global_dock"};
        PanelId activeDocumentPanelId = "horo.viewport";
        float leftPanelWidth = 268.0F;
        float rightPanelWidth = 300.0F;
        float bottomPanelHeight = 250.0F;
        TransparentStringMap<WorkspaceDockArea> panelDockAreas;
        ActivityBarLayout activityBarLayout;
    };

    /** @brief Activation result used by the host to publish panel lifecycle events in order. */
    struct WorkspaceDockActivation final {
        bool wasActive{};
        std::vector<PanelId> displacedPanels;
    };

    /** @brief Maps a valid activity slot to its dock placement. */
    [[nodiscard]] std::optional<WorkspaceDockPlacement> WorkspaceDockPlacementForSlot(ActivityBarSlot slot) noexcept;
    /** @brief Checks whether the panel currently occupies any dock slot. */
    [[nodiscard]] bool IsWorkspaceDockPanelActive(const WorkspaceDockLayoutState &layout, std::string_view panel) noexcept;
    /** @brief Checks whether the panel occupies the requested dock region. */
    [[nodiscard]] bool IsWorkspaceDockPanelActiveIn(const WorkspaceDockLayoutState &layout, std::string_view panel,
                                                    const WorkspaceDockPlacement &placement) noexcept;
    /** @brief Collapses each partially occupied split back to full display. */
    void NormalizeWorkspaceDockLayout(WorkspaceDockLayoutState &layout);
    /** @brief Places a panel and returns the previous occupants in lifecycle notification order.
     * @param layout Current workspace dock state.
     * @param placement Exact requested region.
     * @param panel Panel ID. An empty ID closes the requested area.
     * @return Activation evidence for the host's document selection and event delivery.
     */
    [[nodiscard]] WorkspaceDockActivation ActivateWorkspaceDockPanel(WorkspaceDockLayoutState &layout,
                                                                     const WorkspaceDockPlacement &placement, std::string_view panel);
}  // namespace Horo::Editor
