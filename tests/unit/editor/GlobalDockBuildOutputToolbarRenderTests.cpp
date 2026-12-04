#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Foundation/BuildOutputStore.h"
#include "Horo/Foundation/DataBus.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPaneLayout.h"
#include "editor/screens/workspace/panels/global_dock/panes/build_output/GlobalDockBuildOutputPane.h"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <imgui.h>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>

namespace {
    /** @brief Supplies short representative labels so the wide toolbar fits in its dock. */
    class ToolbarLocalization final : public Horo::Editor::ILocalizationService {
    public:
        [[nodiscard]] const std::string &Get(std::string_view, std::string_view key) const override {
            const std::size_t separator = key.rfind('.');
            const std::string label{key.substr(separator == std::string_view::npos ? 0 : separator + 1)};
            return labels_.try_emplace(std::string{key}, label).first->second;
        }

    private:
        mutable std::unordered_map<std::string, std::string> labels_;
    };

    /** @brief Draws one frame of the pane inside a real ImGui window and returns its navigation. */
    Horo::Editor::BuildOutputNavigation DrawToolbarFrame(Horo::Editor::GlobalDockBuildOutputPane &pane,
                                                         const Horo::Editor::EditorGuiContext &context, const float width,
                                                         const bool openFilters = false) {
        ImGui::SetNextWindowPos({0.0F, 0.0F});
        ImGui::SetNextWindowSize({width + 24.0F, 360.0F});
        ImGui::Begin("Build output toolbar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        if (openFilters)
            ImGui::OpenPopup("##BuildFiltersPopup");
        auto interaction = pane.Draw(ImGui::GetCursorScreenPos(), width, context, std::nullopt);
        if (openFilters)
            REQUIRE(ImGui::IsPopupOpen("##BuildFiltersPopup"));
        ImGui::End();
        CHECK_FALSE(interaction.cancelBuild);
        return std::move(interaction.navigation);
    }
}  // namespace

TEST_CASE("Build Output renders toolbar layouts and routes selected diagnostics", "[unit][editor][gui]") {
    using namespace Horo;
    using namespace Horo::Editor;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = {2200.0F, 720.0F};
    io.DeltaTime = 1.0F / 60.0F;
    ImFont *font = io.Fonts->AddFontDefault();
    static_cast<void>(io.Fonts->Build());

    EngineDataBus engineEvents;
    EditorDataBus editorEvents;
    ToolbarLocalization localization;
    const ThemeContext theme{.fonts = {.sans = font, .sansCompact = font, .sansEmphasis = font}};
    const EditorSettingsSnapshot settings{};
    const EditorGuiContext context{.engineEvents = engineEvents,
                                   .editorEvents = editorEvents,
                                   .localization = localization,
                                   .theme = theme,
                                   .settings = settings};

    BuildOutputStore output{8};
    const auto session = output.BeginSession();
    REQUIRE(session.has_value());
    const auto sourcePath = std::filesystem::temp_directory_path() / "kaynak.cpp";
    const auto sourceUtf8 = sourcePath.u8string();
    output.Append(BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                                    .sessionId = session,
                                    .severity = DiagnosticSeverity::Warning,
                                    .stage = "compile",
                                    .message = "Compiler warning",
                                    .source = DiagnosticSourceLocation{{sourceUtf8.begin(), sourceUtf8.end()}, 7, 3}});
    output.Append(BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                                    .sessionId = session,
                                    .severity = DiagnosticSeverity::Error,
                                    .result = BuildOutputResult::Failed,
                                    .stage = "link",
                                    .message = "Link error"});

    GlobalDockBuildOutputPane pane;
    pane.Attach(&output);

    const auto frame = [&](const float width, const bool filters = false) {
        ImGui::NewFrame();
        auto navigation = DrawToolbarFrame(pane, context, width, filters);
        ImGui::Render();
        return navigation;
    };
    SECTION("The wide toolbar and compact toolbar render without requesting navigation") {
        CHECK(std::holds_alternative<std::monostate>(frame(1800.0F, true)));
        REQUIRE(ImGui::GetDrawData()->CmdListsCount > 0);

        CHECK(std::holds_alternative<std::monostate>(frame(260.0F)));
        REQUIRE(ImGui::GetDrawData()->CmdListsCount > 0);
    }
    SECTION("Source rows and Play Decision rows return the precise destination") {
        const auto sequence = output.AppendWithSequence(BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                                                                          .sessionId = session,
                                                                          .severity = DiagnosticSeverity::Error,
                                                                          .stage = std::string{PlayDecisionDiagnosticStage},
                                                                          .message = "Play Decision problem"});
        REQUIRE(sequence != 0);
        CHECK(std::holds_alternative<std::monostate>(frame(900.0F)));

        const auto metrics = ResolveGlobalDockPaneMetrics();
        const auto padding = ImGui::GetStyle().WindowPadding;
        const auto clickRow = [&](const float row) {
            io.AddMousePosEvent(padding.x + 10.0F,
                                padding.y + metrics.toolbarHeight + metrics.tableHeaderHeight + metrics.tableRowHeight * (row + 0.5F));
            CHECK(std::holds_alternative<std::monostate>(frame(900.0F)));
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            CHECK(std::holds_alternative<std::monostate>(frame(900.0F)));
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            return frame(900.0F);
        };

        const auto sourceNavigation = clickRow(0.0F);
        const auto *source = std::get_if<DiagnosticSourceRequest>(&sourceNavigation);
        REQUIRE(source != nullptr);
        CHECK(source->absolutePath == sourcePath);
        CHECK(source->line == 7);
        CHECK(source->column == 3);

        const auto decisionNavigation = clickRow(2.0F);
        const auto *decision = std::get_if<BuildOutputPlayDecisionLink>(&decisionNavigation);
        REQUIRE(decision != nullptr);
        CHECK(decision->sequence == sequence);
    }
    pane.Detach();
    ImGui::DestroyContext();
}
