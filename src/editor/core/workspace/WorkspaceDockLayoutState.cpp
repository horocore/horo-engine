#include "WorkspaceDockLayoutState.h"

#include <utility>

namespace Horo::Editor {
    namespace {
        enum class SplitSlot {
            First,
            Second
        };

        /** @brief Maps the two side groups and the adjoining bottom group of one activity rail. */
        std::optional<WorkspaceDockPlacement> SideRailPlacement(const std::size_t group, const WorkspaceDockArea side,
                                                                const BottomDockSlot bottom) noexcept {
            switch (group) {
                case 0:
                    return WorkspaceDockPlacement{.area = side, .sideSlot = SideDockSlot::Top};
                case 1:
                    return WorkspaceDockPlacement{.area = side, .sideSlot = SideDockSlot::Bottom};
                case 2:
                    return WorkspaceDockPlacement{.area = WorkspaceDockArea::Bottom, .bottomSlot = bottom};
                default:
                    return {};
            }
        }

        /** @brief Finds the split state for the three split-capable regions. */
        template <typename Layout> auto *SplitDock(Layout &layout, const WorkspaceDockArea area) noexcept {
            using Dock = decltype(&layout.left);
            switch (area) {
                case WorkspaceDockArea::Left:
                    return &layout.left;
                case WorkspaceDockArea::Right:
                    return &layout.right;
                case WorkspaceDockArea::Bottom:
                    return &layout.bottom;
                case WorkspaceDockArea::Document:
                    return Dock{};
            }
            return Dock{};
        }

        /** @brief Adapts the area-specific slot enum to the split's geometric order. */
        std::optional<SplitSlot> RequestedSlot(const WorkspaceDockPlacement &placement) noexcept {
            if (placement.area == WorkspaceDockArea::Bottom) {
                if (!placement.bottomSlot)
                    return {};
                return *placement.bottomSlot == BottomDockSlot::Left ? SplitSlot::First : SplitSlot::Second;
            }
            if (!placement.sideSlot)
                return {};
            return *placement.sideSlot == SideDockSlot::Top ? SplitSlot::First : SplitSlot::Second;
        }

        /** @brief Compares the visible panel in one requested slot. */
        bool IsActiveIn(const WorkspaceSplitDock &dock, const std::string_view panel, const std::optional<SplitSlot> slot) noexcept {
            if (dock.mode == WorkspaceDockMode::Full)
                return dock.full == panel;
            return (slot == SplitSlot::First ? dock.first : dock.second) == panel;
        }

        /** @brief Checks every stored slot when detecting a move of the same panel. */
        bool Contains(const WorkspaceSplitDock &dock, const std::string_view panel) noexcept {
            return dock.full == panel || dock.first == panel || dock.second == panel;
        }

        /** @brief Restores full view for a split with a vacant slot. */
        void Normalize(WorkspaceSplitDock &dock) {
            if (dock.mode != WorkspaceDockMode::Split || (!dock.first.empty() && !dock.second.empty()))
                return;
            dock.full = dock.first.empty() ? std::move(dock.second) : std::move(dock.first);
            dock.first.clear();
            dock.second.clear();
            dock.mode = WorkspaceDockMode::Full;
        }

        /** @brief Clears a moving panel from the area it used to occupy. */
        void RemovePanel(WorkspaceDockLayoutState &layout, const WorkspaceDockArea area, const std::string_view panel) {
            const auto clear = [panel](PanelId &active) {
                if (active == panel)
                    active.clear();
            };
            if (auto *dock = SplitDock(layout, area)) {
                clear(dock->full);
                clear(dock->first);
                clear(dock->second);
            } else if (area == WorkspaceDockArea::Document) {
                clear(layout.activeDocumentPanelId);
            }
            NormalizeWorkspaceDockLayout(layout);
        }

        /** @brief Places a panel into a specific split slot at the existing lifecycle event boundary. */
        void PlaceInSplit(WorkspaceSplitDock &dock, const SplitSlot slot, const std::string_view panel, std::vector<PanelId> &displaced) {
            auto &target = slot == SplitSlot::First ? dock.first : dock.second;
            if (dock.mode == WorkspaceDockMode::Full) {
                const auto previous = std::exchange(dock.full, {});
                dock.first.clear();
                dock.second.clear();
                dock.mode = WorkspaceDockMode::Split;
                target = panel;
                if (previous != panel) {
                    auto &other = slot == SplitSlot::First ? dock.second : dock.first;
                    other = previous;
                }
                return;
            }

            if (dock.first == panel)
                dock.first.clear();
            if (dock.second == panel)
                dock.second.clear();
            displaced.push_back(target);
            target = panel;
        }

        /** @brief Activates full display and retains event ordering for displaced split occupants. */
        void PlaceInFull(WorkspaceSplitDock &dock, const std::string_view panel, std::vector<PanelId> &displaced) {
            displaced.push_back(dock.full);
            displaced.push_back(dock.first);
            displaced.push_back(dock.second);
            dock.mode = WorkspaceDockMode::Full;
            dock.first.clear();
            dock.second.clear();
            dock.full = panel;
        }
    }  // namespace

    /** @copydoc WorkspaceDockPlacementForSlot */
    std::optional<WorkspaceDockPlacement> WorkspaceDockPlacementForSlot(const ActivityBarSlot slot) noexcept {
        switch (slot.rail) {
            case ActivityBarRail::DocumentTop:
                if (slot.groupIndex == 0)
                    return WorkspaceDockPlacement{.area = WorkspaceDockArea::Document};
                return {};
            case ActivityBarRail::Left:
                return SideRailPlacement(slot.groupIndex, WorkspaceDockArea::Left, BottomDockSlot::Left);
            case ActivityBarRail::Right:
                return SideRailPlacement(slot.groupIndex, WorkspaceDockArea::Right, BottomDockSlot::Right);
            case ActivityBarRail::Bottom:
                return {};
        }
        return {};
    }

    /** @copydoc IsWorkspaceDockPanelActive */
    bool IsWorkspaceDockPanelActive(const WorkspaceDockLayoutState &layout, const std::string_view panel) noexcept {
        return !panel.empty() && (Contains(layout.left, panel) || Contains(layout.right, panel) || Contains(layout.bottom, panel) ||
                                  layout.activeDocumentPanelId == panel);
    }

    /** @copydoc IsWorkspaceDockPanelActiveIn */
    bool IsWorkspaceDockPanelActiveIn(const WorkspaceDockLayoutState &layout, const std::string_view panel,
                                      const WorkspaceDockPlacement &placement) noexcept {
        if (const auto *dock = SplitDock(layout, placement.area))
            return IsActiveIn(*dock, panel, RequestedSlot(placement));
        return placement.area == WorkspaceDockArea::Document && layout.activeDocumentPanelId == panel;
    }

    /** @copydoc NormalizeWorkspaceDockLayout */
    void NormalizeWorkspaceDockLayout(WorkspaceDockLayoutState &layout) {
        Normalize(layout.left);
        Normalize(layout.right);
        Normalize(layout.bottom);
    }

    /** @copydoc ActivateWorkspaceDockPanel */
    WorkspaceDockActivation ActivateWorkspaceDockPanel(WorkspaceDockLayoutState &layout, const WorkspaceDockPlacement &placement,
                                                       const std::string_view panel) {
        auto *dock = SplitDock(layout, placement.area);
        if (!dock && placement.area != WorkspaceDockArea::Document)
            return {};

        WorkspaceDockActivation result{.wasActive = IsWorkspaceDockPanelActive(layout, panel)};
        if (!panel.empty()) {
            const auto previous = layout.panelDockAreas.find(panel);
            if (previous != layout.panelDockAreas.end() && previous->second != placement.area)
                RemovePanel(layout, previous->second, panel);
            layout.panelDockAreas[PanelId{panel}] = placement.area;
        }

        if (!dock) {
            layout.activeDocumentPanelId = panel;
        } else if (const auto slot = RequestedSlot(placement); slot && !panel.empty()) {
            PlaceInSplit(*dock, *slot, panel, result.displacedPanels);
        } else {
            PlaceInFull(*dock, panel, result.displacedPanels);
        }
        return result;
    }
}  // namespace Horo::Editor
