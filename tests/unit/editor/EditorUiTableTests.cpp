#include "Horo/Editor/EditorUiTable.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <imgui_internal.h>

namespace {
    using namespace Horo::Editor::Ui;
    using Horo::Editor::Tests::ImGuiTestContext;
    using Horo::Editor::Tests::RenderImGuiFrame;
}

TEST_CASE("Shared table reports the source index of a visible cell", "[unit][editor][headless]") {
    ImGuiTestContext imgui({640.0F, 480.0F});
    const std::array columns{TableColumn{.id = "hidden", .label = "Hidden", .visible = false},
                             TableColumn{.id = "visible", .label = "Visible"}};
    const std::array rows{TableRow{{{"Hidden"}, {"Select record"}}}};
    TableInteraction interaction;
    ImGuiID tableId{};
    const auto draw = [&] {
        ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({540, 380}, ImGuiCond_Always);
        ImGui::Begin("Table fixture");
        tableId = ImGui::GetID("##records");
        interaction = DrawTable({.id = "##records"}, columns, rows, imgui.fonts);
        ImGui::End();
    };
    RenderImGuiFrame(draw);
    RenderImGuiFrame(draw);
    const auto *table = ImGui::TableFindByID(tableId);
    REQUIRE(table);
    REQUIRE(table->ColumnsCount == 1);
    REQUIRE(table->RowPosY2 > table->RowPosY1);

    imgui.io->AddMousePosEvent(table->Columns[0].WorkMinX + 8.0F,
                              table->RowPosY1 + table->RowCellPaddingY + ImGui::GetFontSize() * 0.5F);
    RenderImGuiFrame(draw);
    imgui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RenderImGuiFrame(draw);
    imgui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RenderImGuiFrame(draw);
    CHECK(interaction.activatedRow == 0);
    CHECK(interaction.activatedColumn == 1);
}

TEST_CASE("Shared table renders sparse rows and restores the caller's styles", "[unit][editor][headless]") {
    ImGuiTestContext imgui({640.0F, 480.0F});
    const std::array columns{TableColumn{.id = "empty", .label = "Empty"}};
    const std::array rows{TableRow{}};
    for (const bool selectable : {false, true}) {
        RenderImGuiFrame([&] {
            ImGui::SetNextWindowSize({540, 380}, ImGuiCond_Always);
            ImGui::Begin("Sparse table fixture");
            const auto padding = ImGui::GetStyle().CellPadding;
            const auto textColor = ImGui::GetColorU32(ImGuiCol_Text);
            const auto result = DrawTable({.id = "##sparse", .selectableCells = selectable}, columns, rows, imgui.fonts);
            REQUIRE(ImGui::TableFindByID(ImGui::GetID("##sparse")));
            CHECK_FALSE(result.activatedRow);
            CHECK_FALSE(result.activatedColumn);
            CHECK(ImGui::GetStyle().CellPadding.x == padding.x);
            CHECK(ImGui::GetStyle().CellPadding.y == padding.y);
            CHECK(ImGui::GetColorU32(ImGuiCol_Text) == textColor);
            ImGui::End();
        });
    }
}
