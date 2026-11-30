#include "editor/screens/workspace/panels/global_dock/panes/audio/GlobalDockAudioPane.h"
#include "editor/screens/workspace/panels/global_dock/panes/performance/GlobalDockPerformancePane.h"
#include "editor/screens/workspace/panels/global_dock/panes/physics/GlobalDockPhysicsPane.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <array>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

using Horo::Editor::GlobalDockAudioPane;
using Horo::Editor::GlobalDockPerformancePane;
using Horo::Editor::GlobalDockPhysicsPane;
using Horo::Editor::Tests::EditorGuiContextFixture;

TEMPLATE_TEST_CASE("Diagnostic preview panes render without a runtime backend", "[unit][editor][gui]",
                   GlobalDockAudioPane, GlobalDockPerformancePane, GlobalDockPhysicsPane) {
    EditorGuiContextFixture gui;
    TestType pane;
    for (const float width : std::array{900.0F, 260.0F}) {
        CAPTURE(width);
        gui.imgui.BeginFrame();
        ImGui::SetNextWindowPos({0.0F, 0.0F});
        ImGui::SetNextWindowSize({width + 24.0F, 360.0F});
        ImGui::Begin("Diagnostic preview pane", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        pane.Draw(ImGui::GetCursorScreenPos(), width, gui.context);
        ImGui::End();
        gui.imgui.EndFrame();
        CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
    }
}
