#include "Horo/Editor/EditorUiTable.h"

#include <imgui.h>

namespace Horo::Editor::Ui {
    namespace {
        /** @brief Draws one cell and reports activation in the original column space. */
        void DrawTableCell(const TableProps &props, const TableRow &row, const std::size_t rowIndex, const std::size_t columnIndex,
                           TableInteraction &interaction) {
            const TableCell *cell = columnIndex < row.cells.size() ? &row.cells[columnIndex] : nullptr;
            const char *const text = cell != nullptr ? cell->text.c_str() : "";
            const ImVec4 color = cell != nullptr ? cell->color : Theme::Dim();
            if (!props.selectableCells) {
                ImGui::TextColored(color, "%s", text);
                return;
            }

            ImGui::PushID(static_cast<int>(rowIndex * 1000U + columnIndex));
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            if (ImGui::Selectable(text, false, ImGuiSelectableFlags_AllowOverlap)) {
                interaction.activatedRow = rowIndex;
                interaction.activatedColumn = columnIndex;
            }
            ImGui::PopStyleColor();
            ImGui::PopID();
        }

        /** @brief Submits visible cells in their source-row order. */
        void DrawTableRows(const TableProps &props, const std::span<const TableColumn> columns, const std::span<const TableRow> rows,
                           const float rowHeight, TableInteraction &interaction) {
            for (std::size_t rowIndex = 0; rowIndex < rows.size(); ++rowIndex) {
                const TableRow &row = rows[rowIndex];
                ImGui::TableNextRow(ImGuiTableRowFlags_None, rowHeight);
                std::size_t visibleCellIndex = 0;
                for (std::size_t columnIndex = 0; columnIndex < columns.size(); ++columnIndex) {
                    if (const TableColumn &column = columns[columnIndex]; column.visible) {
                        ImGui::TableSetColumnIndex(static_cast<int>(visibleCellIndex++));
                        DrawTableCell(props, row, rowIndex, columnIndex, interaction);
                    }
                }
            }
        }

        /** @brief Applies the optional fixed width of one visible column. */
        void SetupTableColumn(const TableColumn &column) {
            const ImGuiTableColumnFlags flags = column.width > 0.0F ? ImGuiTableColumnFlags_WidthFixed : ImGuiTableColumnFlags_WidthStretch;
            ImGui::TableSetupColumn(column.label.c_str(), flags, column.width);
        }
    }  // namespace

    /** @copydoc DrawTable */
    TableInteraction DrawTable(const TableProps &props, const std::span<const TableColumn> columns, const std::span<const TableRow> rows,
                               const Theme::Fonts &fonts) {
        TableInteraction interaction;
        std::size_t visibleColumnCount = 0;
        for (const TableColumn &column : columns)
            visibleColumnCount += column.visible ? 1U : 0U;
        if (visibleColumnCount == 0U)
            return interaction;

        const auto &metrics = DesignSystem::MetricsFor(Theme::GetActiveTokens(), props.componentSize);
        const float rowHeight = metrics.minimumHeight;
        const float cellPadX = metrics.paddingX;
        const float cellPadY = metrics.paddingY;
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {cellPadX, cellPadY});
        ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, Theme::U32(Theme::Bg2()));
        ImGui::PushStyleColor(ImGuiCol_Text, Theme::U32(Theme::Dim()));
        ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, Theme::U32(Theme::Border()));
        ImGui::PushStyleColor(ImGuiCol_TableBorderLight, Theme::U32(Theme::Border()));
        ImGui::PushStyleColor(ImGuiCol_Header, Theme::U32(Theme::Hover()));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Theme::U32(Theme::Hover()));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, Theme::U32(Theme::AccentSoft()));

        if (const ImGuiTableFlags flags =
                ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_ScrollY;
            ImGui::BeginTable(props.id, static_cast<int>(visibleColumnCount), flags)) {
            for (const TableColumn &column : columns) {
                if (!column.visible)
                    continue;
                SetupTableColumn(column);
            }
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {cellPadX, cellPadY});
            ImGui::TableHeadersRow();
            ImGui::PopStyleVar();

            DrawTableRows(props, columns, rows, rowHeight, interaction);
            ImGui::EndTable();
        }
        ImGui::PopStyleColor(7);
        ImGui::PopStyleVar();
        static_cast<void>(fonts);
        return interaction;
    }
}  // namespace Horo::Editor::Ui
