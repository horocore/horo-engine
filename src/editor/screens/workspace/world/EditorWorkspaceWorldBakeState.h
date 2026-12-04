#pragma once

/** @file EditorWorkspaceWorldBakeState.h @brief Workspace ownership for World Bake composition and project capture. */

#include "Horo/Application/WorldBakeApplication.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"

#include <memory>
#include <optional>

namespace Horo::Editor {
    /** @brief Owner-lane bake facade, current project inputs and shared reservation for admitted requests. */
    struct EditorWorkspaceController::WorldBakeState final {
        std::optional<Application::WorldBakeApplication> application;
        Application::WorldBakeProjectCapture project;
        OperationStore *operations{};
        std::weak_ptr<const ProjectMutationLease> sourceReservation;
    };
}  // namespace Horo::Editor
