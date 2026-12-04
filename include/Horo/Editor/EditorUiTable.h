#pragma once

/** @file EditorUiTable.h @brief Shared Editor table and cell activation contracts. */
#include "Horo/Editor/EditorTheme.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Horo::Editor::Ui {
    /** @brief One visible/configurable column in a shared data table. */
    struct TableColumn {
        std::string id;
        std::string label;
        float width{0.0F};
        bool visible{true};
    };

    /** @brief One selectable cell in a shared data table row. */
    struct TableCell {
        std::string text;
        ImVec4 color{Theme::Text()};
    };

    /** @brief Row data consumed by the shared data table primitive. */
    struct TableRow {
        std::vector<TableCell> cells;
    };

    /** @brief Rendering options for a shared data table. */
    struct TableProps {
        const char *id{"##Table"};
        DesignSystem::ComponentSize componentSize{DesignSystem::ComponentSize::Small};
        bool selectableCells{true};
    };

    /** @brief Optional activation produced by one selectable table cell. */
    struct TableInteraction {
        std::optional<std::size_t> activatedRow;
        std::optional<std::size_t> activatedColumn;
    };

    /** @brief Draws a themed table with runtime column visibility and selectable cells.
     * @param props Table identity and rendering options.
     * @param columns Source-order columns, including hidden ones.
     * @param rows Source-order rows. Missing cells render with an empty label.
     * @param fonts Editor typography handles retained by the existing table API.
     * @return Activation in the original row and column coordinates, if any.
     */
    [[nodiscard]] TableInteraction DrawTable(const TableProps &props, std::span<const TableColumn> columns, std::span<const TableRow> rows,
                                             const Theme::Fonts &fonts);
}  // namespace Horo::Editor::Ui
