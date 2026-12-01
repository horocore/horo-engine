#pragma once

/** @file BuildActivity.h @brief Shared presentation of retained Editor build work. */
#include "Horo/Application/GameplayBuildService.h"
#include "Horo/Editor/EditorStatusBarModel.h"

namespace Horo::Editor {
    class ILocalizationService;

    inline constexpr const char *BackgroundBuildStatusId = "horo.status.build";
    inline constexpr const char *BackgroundBuildActionId = "horo.build.show";

    /** @brief Determines whether a service build is still active.
     * @param state Current build state. @return True while the build can still advance. */
    [[nodiscard]] bool BuildIsRunning(Application::GameplayBuildState state);

    /** @brief Resolves the text key for an authoritative build state.
     * @param state Valid build state from the service. @return Editor catalog key. */
    [[nodiscard]] const char *BuildStatusKey(Application::GameplayBuildState state);

    /** @brief Projects active work into a background status item.
     * @param build Optional service snapshot. @param localization Editor catalog service.
     * @param modalVisible Whether the build modal is currently showing the work.
     * @return Visible status with optional service progress, or an unavailable item. */
    [[nodiscard]] EditorStatusItemContent BackgroundBuildStatus(const Application::GameplayBuildSnapshot *build,
                                                                const ILocalizationService &localization, bool modalVisible);
}  // namespace Horo::Editor
