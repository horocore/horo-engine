#pragma once

#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/panels/inspector/ui_canvas/UiCanvasInspectorPanel.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceAction.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceDocument.h"

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Horo::Editor::Tests::UiCanvasRendering {
    /** @brief Stable long localized labels exercise shared field wrapping and sizing. */
    class LongUiLabels final : public ILocalizationService {
    public:
        const std::string &Get(std::string_view, const std::string_view key) const override {
            return messages_.try_emplace(std::string(key), "Uzun yerelleştirilmiş arayüz özelliği " + std::string(key)).first->second;
        }

        [[nodiscard]] bool Saw(const std::string_view key) const {
            return messages_.contains(std::string{key});
        }

    private:
        mutable std::unordered_map<std::string, std::string> messages_;
    };

    /** @brief CPU-only ImGui context owns frames and fonts; no native renderer evidence is implied. */
    struct UiFrame final {
        UiFrame() {
            ImGui::CreateContext();
            auto &io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = {640, 900};
            io.DeltaTime = 1.0F / 60;
            io.Fonts->AddFontDefault();
            static_cast<void>(io.Fonts->Build());
        }

        ~UiFrame() {
            ImGui::DestroyContext();
        }

        UiFrame(const UiFrame &) = delete;
        UiFrame &operator=(const UiFrame &) = delete;
    };

    /** @brief Shared frame fixture keeps every context borrow within its owner lifetime. */
    struct UiRenderHarness final {
        UiFrame frame;
        Horo::EngineDataBus engine;
        EditorDataBus events;
        LongUiLabels localization;
        ImFont *font = ImGui::GetIO().Fonts->Fonts.front();
        Theme::Fonts fonts{.sans = font, .sansCompact = font, .sansEmphasis = font};
        ThemeContext theme{.fonts = fonts};
        EditorSettingsSnapshot settings;
        EditorGuiContext context{.engineEvents = engine,
                                 .editorEvents = events,
                                 .localization = localization,
                                 .theme = theme,
                                 .settings = settings};
    };

    /** @brief Passive source refreshes must never submit a document mutation. */
    inline void DrawSource(UiCanvasInspectorPanel &panel, const UiCanvasWorkspaceDocument &source, const UiRenderHarness &harness) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({180, 850});
        ImGui::Begin("UiCanvasInspectorHost", nullptr, ImGuiWindowFlags_NoSavedSettings);
        UiCanvasWorkspaceAction output;
        panel.Draw(source, harness.context, output);
        CHECK(output.kind == UiCanvasActionKind::None);
        CHECK_FALSE(output.presentation.has_value());
        ImGui::End();
        ImGui::Render();
    }
}  // namespace Horo::Editor::Tests::UiCanvasRendering
