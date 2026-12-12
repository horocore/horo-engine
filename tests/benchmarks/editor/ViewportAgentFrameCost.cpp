/** @file
 * @brief Opt-in CPU measurement of the editor viewport with viewport review disabled or available but idle.
 */
#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "Horo/Foundation/DataBus.h"
#include "ViewportPanelRenderSupport.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/panels/viewport/ViewportPanel.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <imgui.h>
#include <optional>
#include <vector>

namespace {
    using namespace Horo::Editor;

    /** @brief Times only the panel draw within a complete, settled ImGui frame. */
    std::chrono::steady_clock::duration DrawViewportFrame(ViewportPanel &panel, const EditorWorkspaceViewModel &viewModel,
                                                          EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0.0F, 0.0F});
        ImGui::SetNextWindowSize({840.0F, 560.0F});
        ImGui::Begin("ViewportAgentFrameCost", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        const auto start = std::chrono::steady_clock::now();
        panel.DrawPanel(ImGui::GetCursorScreenPos(), {800.0F, 500.0F}, viewModel, command, context);
        const auto elapsed = std::chrono::steady_clock::now() - start;
        ImGui::End();
        ImGui::Render();
        return elapsed;
    }
}  // namespace

TEST_CASE("Measure idle viewport agent panel cost", "[.][viewport-agent-frame-cost]") {
    using namespace Horo;
    using namespace Horo::Editor;

    const bool enabled = GENERATE(false, true);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = {960.0F, 640.0F};
    io.DeltaTime = 1.0F / 60.0F;
    io.Fonts->AddFontDefault();
    static_cast<void>(io.Fonts->Build());

    EngineDataBus engineEvents;
    EditorDataBus editorEvents;
    Horo::Editor::Tests::ViewportRenderSupport::TestLocalization localization;
    const auto font = io.Fonts->Fonts.front();
    const ThemeContext theme{.fonts = {.sans = font, .sansCompact = font, .sansEmphasis = font}};
    const EditorSettingsSnapshot settings{};
    const EditorGuiContext context{.engineEvents = engineEvents,
                                   .editorEvents = editorEvents,
                                   .localization = localization,
                                   .theme = theme,
                                   .settings = settings};
    EditorWorkspaceViewModel viewModel;
    viewModel.objects.resize(4'096);
    EditorWorkspaceViewCommandData command;
    Horo::Editor::Tests::ViewportRenderSupport::FakeViewportSurface renderer;
    ViewportPanel panel;
    PanelContext panelContext{.dataBus = editorEvents, .viewportRenderer = &renderer};
    unsigned offers{};
    unsigned captures{};
    if (enabled) {
        panelContext.offerAgentViewportReview = [&](EditorWorkspaceViewCommandData &) {
            ++offers;
        };
        panelContext.captureAgentViewport = [&](AgentViewportComponents) {
            ++captures;
            return std::optional<AgentSceneSelectionSnapshot>{};
        };
    }
    panel.OnAttach(panelContext);

    for (int frame = 0; frame < 100; ++frame)
        DrawViewportFrame(panel, viewModel, command, context);
    constexpr std::size_t Samples = 10'000;
    std::vector<std::chrono::steady_clock::duration> timings(Samples);
    std::chrono::steady_clock::duration elapsed{};
    for (auto &duration : timings) {
        duration = DrawViewportFrame(panel, viewModel, command, context);
        elapsed += duration;
    }
    const auto vertices = ImGui::GetDrawData()->TotalVtxCount;
    const auto indices = ImGui::GetDrawData()->TotalIdxCount;
    panel.OnDetach();
    ImGui::DestroyContext();

    const double nanosecondsPerFrame = std::chrono::duration<double, std::nano>(elapsed).count() / Samples;
    // Rank the samples after the timed loop so sorting does not perturb later frames.
    std::ranges::sort(timings);
    const auto percentile = [&](std::size_t percent) {
        return std::chrono::duration<double, std::nano>(timings[Samples * percent / 100 - 1]).count();
    };
    INFO((enabled ? "idle" : "disabled") << ": mean " << nanosecondsPerFrame << " ns/frame, p50 " << percentile(50) << " ns, p95 "
                                         << percentile(95) << " ns, p99 " << percentile(99) << " ns, " << vertices << " vertices, "
                                         << indices << " indices");
    CHECK(localization.RequestedReviewLabel() == enabled);
    CHECK(offers == 0);
    CHECK(captures == 0);
    CHECK(vertices > 0);
    CHECK(command.command == EditorWorkspaceViewCommand::None);
}
