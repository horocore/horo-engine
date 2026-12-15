#include "TerrainViewportCookControls.h"

#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Foundation/ErrorCode.h"

namespace Horo::Editor {
    /** @copydoc DrawTerrainViewportCookButton */
    bool DrawTerrainViewportCookButton(const bool enabled, const ILocalizationService &localization) {
        return Ui::Button({.label = localization.Get("editor", "terrain.tools.cook").c_str(),
                           .variant = Ui::ButtonVariant::Secondary,
                           .enabled = enabled});
    }

    /** @copydoc DrawTerrainViewportCancelCookButton */
    bool DrawTerrainViewportCancelCookButton(const bool enabled, const ILocalizationService &localization) {
        return Ui::Button({.label = localization.Get("editor", "terrain.tools.cancel_cook").c_str(),
                           .variant = Ui::ButtonVariant::Secondary,
                           .enabled = enabled});
    }

    /** @copydoc DrawTerrainViewportCookStatus */
    void DrawTerrainViewportCookStatus(const bool running, const bool current, const std::optional<TerrainViewportCookOutcome> &outcome,
                                       const ILocalizationService &localization, const Theme::Fonts &fonts) {
        const char *key = running ? "terrain.tools.cooking" : current ? "terrain.tools.cooked" : "terrain.tools.cook_hint";
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, localization.Get("editor", key), Theme::Muted(), fonts);
        if (!outcome)
            return;
        if (const auto *error = outcome->error) {
            Ui::ErrorText(error->code.Value().c_str(), fonts);
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, error->message, Theme::Err(), fonts);
        } else if (!current) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, localization.Get("editor", "terrain.tools.cook_stale"), Theme::Muted(),
                            fonts);
        }
    }
}  // namespace Horo::Editor
