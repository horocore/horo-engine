#pragma once

/** @file RecentProjectTypes.h @brief Recent-project data projected for Editor screens. */

#include "Horo/Application/ProjectCompatibilityStatus.h"
#include "Horo/Application/ProjectVersion.h"

#include <cstdint>
#include <optional>
#include <string>

namespace Horo::Editor {
    /** @brief Freshness of compatibility metadata projected into one recent-project card. */
    enum class RecentProjectInspectionState : std::uint8_t {
        Cached,
        Refreshing,
        Fresh,
    };

    /** @brief Display-only typed compatibility projection; never project-open authority. */
    struct RecentProjectCompatibilityProjection {
        std::optional<Horo::Application::EngineReleaseVersion> projectVersion;
        Horo::Application::ProjectCompatibilityStatus status{Horo::Application::ProjectCompatibilityStatus::Inaccessible};
        Horo::Application::EngineReleaseVersion targetVersion;
        RecentProjectInspectionState inspectionState{RecentProjectInspectionState::Cached};
    };

    /**
     * @brief Recent project entry shown by Welcome and Project Browser screens.
     */
    struct RecentProjectEntry {
        std::string name;
        std::string rootPath;
        std::string lastOpenedLabel;
        std::string thumbnailKey;
        std::optional<RecentProjectCompatibilityProjection> compatibility;
    };
}  // namespace Horo::Editor
