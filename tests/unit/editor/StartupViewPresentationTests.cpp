#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/GuiContentRegion.h"
#include "editor/screens/project_loading/ProjectLoadingView.h"
#include "editor/screens/welcome/WelcomeView.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cfloat>
#include <filesystem>
#include <imgui_internal.h>
#include <optional>
#include <string>
#include <string_view>

namespace {
    Horo::Editor::RecentProjectEntry MakeRecentProject(const Horo::Application::ProjectCompatibilityStatus status,
                                                       const Horo::Editor::RecentProjectInspectionState inspectionState) {
        using namespace Horo::Editor;
        return RecentProjectEntry{
            .name = "Example Project",
            .rootPath = "/projects/example",
            .lastOpenedLabel = "Yesterday",
            .thumbnailKey = "example",
            .compatibility =
                RecentProjectCompatibilityProjection{
                    .status = status,
                    .inspectionState = inspectionState,
                },
        };
    }
}  // namespace

TEST_CASE("Welcome presentation renders recent-project compatibility states and news", "[unit][editor][gui][welcome]") {
    using namespace Horo;
    using namespace Horo::Application;
    using namespace Horo::Editor;

    Horo::Editor::Tests::EditorGuiContextFixture fixture;
    static constexpr std::array statuses{
        ProjectCompatibilityStatus::Current,
        ProjectCompatibilityStatus::CompatibleReleaseLine,
        ProjectCompatibilityStatus::AutomaticMigrationRequired,
        ProjectCompatibilityStatus::RecoveryRequired,
        ProjectCompatibilityStatus::FutureVersion,
        ProjectCompatibilityStatus::MigrationPathMissing,
        ProjectCompatibilityStatus::RequiredProviderUnavailable,
        ProjectCompatibilityStatus::Corrupt,
        ProjectCompatibilityStatus::Inaccessible,
    };

    WelcomeViewModel model{
        .productName = "Horo",
        .statusLabel = "Ready",
        .whatsNew = {WhatsNewEntry{"Release", "Editor workflows", "Improved editor workflows."},
                     WhatsNewEntry{"Docs", "Architecture", "Updated architecture guidance."}},
    };
    for (std::size_t index = 0; index < statuses.size(); ++index) {
        model.recentProjects.push_back(MakeRecentProject(statuses[index], index == 0 ? RecentProjectInspectionState::Refreshing
                                                                                     : RecentProjectInspectionState::Fresh));
    }
    model.recentProjects.push_back(RecentProjectEntry{"Legacy Project", "/projects/legacy", "Last week", "legacy", std::nullopt});
    WelcomeViewState state;

    fixture.imgui.BeginFrame();
    const WelcomeViewResult result =
        DrawWelcomeView(model, state, fixture.context, WelcomeViewAssets{}, GuiContentRegion{0.0F, 0.0F, 1280.0F, 800.0F});
    fixture.imgui.EndFrame();

    REQUIRE(result.command == WelcomeViewCommand::None);
    REQUIRE(result.openRecentIndex == -1);
    REQUIRE(model.recentProjects.size() == statuses.size() + 1);
}

TEST_CASE("Project loading presentation renders active cancelled and failure states", "[unit][editor][gui][project-loading]") {
    using namespace Horo::Editor;

    Horo::Editor::Tests::EditorGuiContextFixture fixture;
    const GuiContentRegion content{0.0F, 0.0F, 1280.0F, 800.0F};
    std::array states{
        ProjectLoadingViewState{.projectName = "Active", .projectRoot = "/projects/active", .progress = 42.0F},
        ProjectLoadingViewState{.projectName = "Cancelled", .projectRoot = "/projects/cancelled", .progress = 60.0F, .isCancelled = true},
        ProjectLoadingViewState{.projectName = "Retryable",
                                .projectRoot = "/projects/retryable",
                                .progress = 75.0F,
                                .statusText = "Import failed",
                                .hasFailed = true,
                                .canRetry = true},
        ProjectLoadingViewState{.projectName = "Failed",
                                .projectRoot = "/projects/failed",
                                .progress = 100.0F,
                                .statusText = "Project cannot be opened",
                                .hasFailed = true},
    };

    for (auto &state : states) {
        fixture.imgui.BeginFrame();
        const ProjectLoadingViewCommand command = DrawProjectLoadingView(state, fixture.context, content);
        fixture.imgui.EndFrame();
        REQUIRE(command == ProjectLoadingViewCommand::None);
        const auto *fallback = ImGui::FindWindowByName("Debug##Default");
        REQUIRE((fallback == nullptr || !fallback->Active));
    }
}

namespace {
    struct LoadingRecoveryBounds {
        float buttonTop{FLT_MAX};
        float progressBottom{-FLT_MAX};
        float buttonRight{-FLT_MAX};
        float buttonBottom{-FLT_MAX};
        float textRight{-FLT_MAX};
        int errorVertices{};
    };

    LoadingRecoveryBounds MeasureLoadingRecoveryBounds(const ImGuiWindow &modal, const float footerTop) {
        using namespace Horo::Editor;
        LoadingRecoveryBounds bounds;
        const auto whitePixel = ImGui::GetDrawListSharedData()->TexUvWhitePixel;
        for (const auto &vertex : modal.DrawList->VtxBuffer) {
            if (vertex.col == ImGui::GetColorU32(Theme::Err()))
                ++bounds.errorVertices;
            // Include the antialiased fringe when recovering fill bounds; its alpha varies with tessellation.
            constexpr ImU32 rgbMask = ~IM_COL32_A_MASK;
            if ((vertex.col & rgbMask) == (ImGui::GetColorU32(Theme::Err()) & rgbMask) && vertex.uv.x == whitePixel.x &&
                vertex.uv.y == whitePixel.y)
                bounds.progressBottom = std::max(bounds.progressBottom, vertex.pos.y);
            if ((vertex.col & rgbMask) == (ImGui::GetColorU32(Theme::Bg3()) & rgbMask)) {
                bounds.buttonTop = std::min(bounds.buttonTop, vertex.pos.y);
                bounds.buttonRight = std::max(bounds.buttonRight, vertex.pos.x);
                bounds.buttonBottom = std::max(bounds.buttonBottom, vertex.pos.y);
            }
            if (vertex.col == ImGui::GetColorU32(Theme::Text()) && vertex.pos.y >= footerTop)
                bounds.textRight = std::max(bounds.textRight, vertex.pos.x);
        }
        return bounds;
    }
}  // namespace

TEST_CASE("Loading recovery actions keep padding and failures use error colors", "[unit][editor][gui][project-loading-layout]") {
    using namespace Horo::Editor;
    const auto locale = GENERATE("en-US", "tr-TR");
    const int scale = GENERATE(100, 150, 200);
    const float viewportWidth = GENERATE(1280.0F, 360.0F);
    Tests::EditorGuiContextFixture fixture{{viewportWidth, 1000.0F}};

    struct RestoreScale {
        ~RestoreScale() {
            Theme::SetUiScalePercent(100);
        }
    } restore;

    Theme::SetUiScalePercent(scale);
    REQUIRE(fixture.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                                 (std::string{locale} + ".json")));
    REQUIRE(fixture.localization.Prepare(LocaleTag{locale}));
    REQUIRE(fixture.localization.ActivatePrepared());
    ProjectLoadingViewState state{.projectName = "SuperProject28",
                                  .progress = 100.0F,
                                  .statusText = "Derived project state could not be rebuilt safely.",
                                  .hasFailed = true,
                                  .canRetry = true};
    const auto draw = [&] {
        fixture.imgui.BeginFrame();
        const auto command = DrawProjectLoadingView(state, fixture.context, {0, 0, viewportWidth, 1000});
        fixture.imgui.EndFrame();
        return command;
    };
    REQUIRE(draw() == ProjectLoadingViewCommand::None);
    REQUIRE(draw() == ProjectLoadingViewCommand::None);
    ImGuiWindow *modal{};
    for (auto *window : GImGui->Windows)
        if (std::string_view{window->Name}.find("/LoadingModal_") != std::string_view::npos)
            modal = window;
    REQUIRE(modal != nullptr);
    const auto &tokens = Theme::GetActiveTokens();
    const auto &metrics = DesignSystem::MetricsFor(tokens, DesignSystem::ComponentSize::Medium);
    const float inset = DesignSystem::SpacingFor(tokens, DesignSystem::SpacingSize::Large);
    const float footerTop = modal->Pos.y + modal->Size.y - inset - metrics.minimumHeight;
    const auto bounds = MeasureLoadingRecoveryBounds(*modal, footerTop);
    INFO(locale << ", scale=" << scale << ", width=" << viewportWidth);
    CHECK(bounds.errorVertices > 12);  // Status text, percentage, and filled progress bar all carry error color.
    CHECK(bounds.buttonTop - bounds.progressBottom ==
          Catch::Approx(DesignSystem::SpacingFor(tokens, DesignSystem::SpacingSize::Medium)).margin(2.0F));
    CHECK(bounds.buttonRight == Catch::Approx(modal->Pos.x + modal->Size.x - inset).margin(1.5F));
    CHECK(bounds.buttonBottom == Catch::Approx(modal->Pos.y + modal->Size.y - inset).margin(1.5F));
    CHECK(bounds.textRight > modal->Pos.x);
    CHECK(bounds.buttonRight - bounds.textRight >= metrics.paddingX - 2.0F);
    CHECK(modal->Pos.y + modal->Size.y <= 1000.0F);
    ImGui::ActivateItemByID(modal->GetID("###action.retry"));
    CHECK(draw() == ProjectLoadingViewCommand::Retry);
    ImGui::ActivateItemByID(modal->GetID("###action.back"));
    CHECK(draw() == ProjectLoadingViewCommand::Back);
}
