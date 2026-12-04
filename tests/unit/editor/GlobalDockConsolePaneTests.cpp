#include "Horo/Foundation/Logging/StructuredLogStore.h"
#include "editor/screens/workspace/panels/global_dock/panes/console/GlobalDockConsolePane.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <optional>
#include <vector>

namespace {
    /** @brief Records the revision requested by each frame while using the real log store. */
    class ConsoleLogQuery final : public Horo::Log::IStructuredLogQuery {
    public:
        [[nodiscard]] std::optional<Horo::Log::StructuredLogSnapshot> SnapshotIfChanged(const std::uint64_t revision) const override {
            revisions.push_back(revision);
            return logs.SnapshotIfChanged(revision);
        }

        Horo::Log::StructuredLogStore logs{8};
        mutable std::vector<std::uint64_t> revisions;
    };
}  // namespace

TEST_CASE("Console reads log revisions only while attached", "[unit][editor][gui]") {
    using Horo::Editor::GlobalDockConsolePane;
    using Horo::Editor::Tests::EditorGuiContextFixture;

    ConsoleLogQuery query;
    query.logs.Append({.category = "editor.console.test", .message = "Build complete"});
    const auto snapshot = query.logs.SnapshotIfChanged(0);
    REQUIRE(snapshot);
    REQUIRE(snapshot->revision != 0);

    EditorGuiContextFixture gui;
    GlobalDockConsolePane pane;
    const auto draw = [&](const float width) {
        gui.imgui.BeginFrame();
        ImGui::SetNextWindowPos({0.0F, 0.0F});
        ImGui::SetNextWindowSize({width + 24.0F, 360.0F});
        ImGui::Begin("Console pane", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        pane.Draw(ImGui::GetCursorScreenPos(), width, gui.context);
        ImGui::End();
        gui.imgui.EndFrame();
        CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
    };

    pane.Attach(&query);
    draw(900.0F);
    draw(260.0F);
    pane.Detach();
    draw(900.0F);
    CHECK(query.revisions == std::vector<std::uint64_t>{0, snapshot->revision});

    pane.Attach(&query);
    draw(900.0F);
    CHECK(query.revisions == std::vector<std::uint64_t>{0, snapshot->revision, 0});
}
