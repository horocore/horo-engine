#pragma once

/** @file UiPresets.h
 * @brief Copy-on-create reference compositions using only public Runtime UI document contracts.
 */

#include "Horo/Runtime/Ui/UiElementCatalog.h"
#include "Horo/Runtime/Ui/UiErrors.h"

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace Horo::Examples::UiPresets {
    using Runtime::Ui::UiAccessibilityRole;
    using Runtime::Ui::UiElementKind;

    /** @brief One named control or text row in an authored vertical stack. */
    struct Row final {
        UiElementKind kind;
        UiAccessibilityRole role;
        std::string_view key;
        std::string_view fallback;
    };

    inline constexpr Row Health{UiElementKind::ProgressBar, UiAccessibilityRole::Progress, "health", "Health"};
    inline constexpr Row Settings{UiElementKind::Button, UiAccessibilityRole::Button, "settings", "Settings"};
    inline constexpr std::array MainMenu{Row{UiElementKind::Text, UiAccessibilityRole::Heading, "main_menu", "Main menu"},
                                         Row{UiElementKind::Button, UiAccessibilityRole::Button, "play", "Play"}, Settings};
    inline constexpr std::array PauseMenu{Row{UiElementKind::Text, UiAccessibilityRole::Heading, "paused", "Paused"},
                                          Row{UiElementKind::Button, UiAccessibilityRole::Button, "resume", "Resume"}, Settings};
    inline constexpr std::array Hud{Health, Row{UiElementKind::Text, UiAccessibilityRole::StaticText, "objective", "Reach the gate"}};
    inline constexpr std::array HealthBar{Health};
    inline constexpr std::array Dialogue{Row{UiElementKind::Text, UiAccessibilityRole::StaticText, "dialogue", "The gate is open."},
                                         Row{UiElementKind::Button, UiAccessibilityRole::Button, "next", "Continue"}};
    inline constexpr std::array Loading{Row{UiElementKind::ProgressBar, UiAccessibilityRole::Progress, "loading", "Loading"}};
    inline constexpr std::array Prompt{Row{UiElementKind::Text, UiAccessibilityRole::Heading, "confirm", "Leave this session?"},
                                       Row{UiElementKind::Button, UiAccessibilityRole::Button, "leave", "Leave"},
                                       Row{UiElementKind::Button, UiAccessibilityRole::Button, "cancel", "Cancel"}};
    inline constexpr std::array SettingsForm{Row{UiElementKind::Text, UiAccessibilityRole::Heading, "settings", "Settings"},
                                             Row{UiElementKind::Toggle, UiAccessibilityRole::Toggle, "captions", "Captions"},
                                             Row{UiElementKind::Slider, UiAccessibilityRole::Slider, "volume", "Volume"}};

    /**
     * @brief Materializes one ordinary standalone canvas without live bindings or linked template ownership.
     * @param document Project-issued document identity.
     * @param canvas Project-issued canvas identity.
     * @param ids One root ID followed by one ID per row in authored order.
     * @param rows A reference composition. Text is localized with an English fallback.
     * @return A complete first revision, or the original typed validation error. No partial output is published.
     */
    [[nodiscard]] inline Result<Runtime::Ui::UiDocument> Create(Runtime::Ui::UiDocumentId document, Runtime::Ui::UiCanvasId canvas,
                                                                std::span<const Runtime::Ui::UiElementId> ids, std::span<const Row> rows) {
        using namespace Runtime::Ui;
        using Output = Result<UiDocument>;
        if (rows.empty() || ids.empty() || ids.size() - 1 != rows.size())
            return Output::Failure(MakeError(UiErrors::DocumentInvalid));
        UiDocumentBuilder builder{document, UiDocumentRevision::Create(1).Value()};
        if (auto added = builder.AddCanvas({.id = canvas, .rootElement = ids.front(), .referenceResolution = {1280, 720}});
            added.HasError())
            return Output::Failure(added.ErrorValue());
        auto root = CreateUiElement(UiElementKind::Canvas, ids.front(), {});
        if (root.HasError())
            return Output::Failure(root.ErrorValue());
        auto canvasElement = std::move(root).Value();
        auto &layout = canvasElement.presentation->layout;
        layout.container.gap = 12 * UiScalarUnitsPerDip;
        layout.container.crossAlignment = UiLayoutAlignment::Center;
        layout.container.mainAlignment = UiLayoutDistribution::Center;
        if (auto added = builder.AddElement(std::move(canvasElement)); added.HasError())
            return Output::Failure(added.ErrorValue());

        for (std::size_t index = 0; index < rows.size(); ++index) {
            const auto &row = rows[index];
            auto element = CreateUiElement(row.kind, ids[index + 1], ids.front());
            if (element.HasError())
                return Output::Failure(element.ErrorValue());
            auto key = UiMessageKey::Create("ui_presets", row.key);
            if (key.HasError())
                return Output::Failure(key.ErrorValue());
            auto name = UiLocalizedText::Create(std::move(key).Value(), std::string{row.fallback});
            if (name.HasError())
                return Output::Failure(name.ErrorValue());
            auto control = std::move(element).Value();
            auto &presentation = *control.presentation;
            presentation.layout.width = UiLength::Percent(48);
            presentation.layout.maximumWidth = UiLength::Dip(420 * UiScalarUnitsPerDip);
            presentation.layout.minimumHeight = UiLength::Dip(48 * UiScalarUnitsPerDip);
            presentation.state.focusable =
                row.kind == UiElementKind::Button || row.kind == UiElementKind::Toggle || row.kind == UiElementKind::Slider;
            presentation.accessibility = UiElementAccessibility{.role = row.role, .name = name.Value()};
            if (row.kind == UiElementKind::Text)
                presentation.localizedText = std::move(name).Value();
            if (auto added = builder.AddElement(std::move(control)); added.HasError())
                return Output::Failure(added.ErrorValue());
        }
        return std::move(builder).Build();
    }
}  // namespace Horo::Examples::UiPresets
