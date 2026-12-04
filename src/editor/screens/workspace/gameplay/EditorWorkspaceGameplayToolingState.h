#pragma once

/** @file EditorWorkspaceGameplayToolingState.h @brief Owner-lane gameplay build and test state for one workspace. */

#include "Horo/Application/GameplayBuildContracts.h"
#include "Horo/Application/GameplayBuildRequest.h"
#include "Horo/Application/GameplayTestEnvironment.h"
#include "Horo/Foundation/OperationId.h"

#include <memory>
#include <optional>

namespace Horo::Application {
    class GameplayBuildService;
    class GameplayTestService;
}  // namespace Horo::Application

namespace Horo::Editor {
    struct EditorBuildCommandEndpoint;
    struct EditorTestCommandEndpoint;

    /** @brief Keeps Play build tracking and approved tool endpoints with their application service bindings. */
    struct EditorWorkspaceGameplayToolingState final {
        Application::GameplayBuildService *builds{};
        Application::GameplayBuildEnvironment buildEnvironment;
        Application::GameplayTestService *tests{};
        Application::GameplayTestEnvironment testEnvironment;
        std::optional<Application::GameplayBuildSessionId> workspaceBuildSession;
        bool playAfterBuild{};
        std::shared_ptr<const EditorBuildCommandEndpoint> buildCommandEndpoint;
        std::shared_ptr<const EditorTestCommandEndpoint> testCommandEndpoint;
        std::optional<Application::GameplayBuildSessionId> commandBuildSession;
        std::optional<OperationId> commandTestOperation;
    };
}  // namespace Horo::Editor
