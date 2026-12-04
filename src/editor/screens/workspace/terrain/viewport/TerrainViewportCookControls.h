#pragma once

/** @file TerrainViewportCookControls.h @brief Synchronous controls and outcome display for Terrain source cooking. */

#include <optional>

namespace Horo {
    struct Error;
}

namespace Horo::Editor {
    class ILocalizationService;

    namespace Theme {
        struct Fonts;
    }

    /** @brief A retained cook result with its optional borrowed failure. */
    struct TerrainViewportCookOutcome final {
        const Error *error{}; /**< Null for success, valid through the current draw otherwise. */
    };

    /** @brief Draws the Cook button and returns whether the eligible action was pressed.
     * @param enabled Whether the mounted document can start a cook.
     * @param localization Shared editor text catalog.
     * @return True only for an accepted press.
     */
    [[nodiscard]] bool DrawTerrainViewportCookButton(bool enabled, const ILocalizationService &localization);

    /** @brief Draws the Cancel Cook button and returns whether the eligible action was pressed.
     * @param enabled Whether the mounted document can cancel the running attempt.
     * @param localization Shared editor text catalog.
     * @return True only for an accepted press.
     */
    [[nodiscard]] bool DrawTerrainViewportCancelCookButton(bool enabled, const ILocalizationService &localization);

    /** @brief Draws current cook liveness and any retained result.
     * @param running Whether the workspace has an active cook attempt.
     * @param current Whether the displayed document matches the adopted cook result.
     * @param outcome Empty when the document has no retained result.
     * @param localization Shared editor text catalog.
     * @param fonts Shared editor typography.
     */
    void DrawTerrainViewportCookStatus(bool running, bool current, const std::optional<TerrainViewportCookOutcome> &outcome,
                                       const ILocalizationService &localization, const Theme::Fonts &fonts);
}  // namespace Horo::Editor
