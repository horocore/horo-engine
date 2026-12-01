#pragma once

/** @file WelcomeViewModel.h @brief Immutable data for the welcome view. */

#include "Horo/Editor/RecentProjectTypes.h"

#include <array>
#include <string>
#include <vector>

namespace Horo::Editor {
    /**
     * @brief A single 'What's New' card entry shown on the Welcome Screen.
     *
     * Data is projected at build time from the reviewed release-notes snapshot via GeneratedBuildInfo.h.
     * Defined here (not in the generated header) so public consumers do not need
     * the generated include path.
     */
    struct WhatsNewEntry {
        const char *tag = "";    ///< Card category label, e.g. "Release Notes"
        const char *title = "";  ///< Card headline
        const char *body = "";   ///< Short description (≤120 chars)
    };

    /**
     * @brief Immutable data required by the welcome screen renderer.
     */
    struct WelcomeViewModel {
        std::string productName;
        std::string statusLabel;
        std::vector<RecentProjectEntry> recentProjects;
        /// Up to two 'What's New' entries projected from the reviewed release-notes snapshot at build time.
        std::array<WhatsNewEntry, 2> whatsNew{};
    };
}  // namespace Horo::Editor
