#pragma once

/** @file DefaultWorkspacePanelFactories.h @brief Construction interfaces for built-in workspace panels. */

#include <memory>

namespace Horo::Editor {
    class IWorkspacePanel;

    /** @brief Creates a hierarchy panel. @return Owning panel reference for the workspace registry. */
    [[nodiscard]] std::shared_ptr<IWorkspacePanel> CreateHierarchyPanel();
    /** @brief Creates an inspector panel. @return Owning panel reference for the workspace registry. */
    [[nodiscard]] std::shared_ptr<IWorkspacePanel> CreateInspectorPanel();
    /** @brief Creates a viewport panel. @return Owning panel reference for the workspace registry. */
    [[nodiscard]] std::shared_ptr<IWorkspacePanel> CreateViewportPanel();
    /** @brief Creates a world composition panel. @return Owning panel reference for the workspace registry. */
    [[nodiscard]] std::shared_ptr<IWorkspacePanel> CreateWorldCompositionPanel();
}  // namespace Horo::Editor
