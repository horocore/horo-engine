#pragma once

/** @file WorkspaceToolbar.h @brief Project identity and transport presentation for the Editor workspace. */

#include "EditorPlayState.h"

#include <cstdint>
#include <string>

struct ImVec2;

namespace Horo::Editor {
    class ILocalizationService;

    namespace Theme {
        struct Fonts;
    }

    /** @brief Unscaled height reserved for the toolbar row by the workspace layout. */
    inline constexpr float kWorkspaceToolbarHeight = 36.0F;

    /** @brief Action requested by a toolbar control in the current frame. */
    enum class WorkspaceToolbarAction : std::uint8_t {
        None,
        Start,
        Stop,
        Pause,
        Resume,
        Step,
        OpenProfiles,
    };

    /** @brief Current project name and Play state borrowed from the workspace for one draw. */
    struct WorkspaceToolbarFrame final {
        const std::string &projectName;
        EditorPlayState playState{EditorPlayState::Idle};
        bool hasProject{};
    };

    /** @brief Draws the project identity and transport using the allocated toolbar row.
     * @param position Screen origin of the row.
     * @param size Allocated row extent.
     * @param frame Current project and lifecycle evidence.
     * @param localization Active labels and tooltips.
     * @param fonts Active theme fonts.
     * @return The activated action or None.
     */
    [[nodiscard]] WorkspaceToolbarAction DrawWorkspaceProjectToolbar(const ImVec2 &position, const ImVec2 &size,
                                                                     const WorkspaceToolbarFrame &frame,
                                                                     const ILocalizationService &localization,
                                                                     const Theme::Fonts &fonts);
}  // namespace Horo::Editor
