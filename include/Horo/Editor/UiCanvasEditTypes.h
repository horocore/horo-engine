#pragma once

/** @file UiCanvasEditTypes.h
 * @brief Detached Canvas edit, hierarchy and theme values shared by presentation and its state owners.
 */

#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Runtime/Ui/UiElementCatalog.h"
#include "Horo/Runtime/Ui/UiStyle.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>

namespace Horo::Editor {
    /** @brief Editor-owned identity of one committed in-memory UI Canvas state. */
    struct UiCanvasDocumentStateId final {
        std::uint64_t value{};       /**< Monotonic publication fence; undo/redo never restore this value. */
        DocumentInstanceId instance; /**< Exact workspace incarnation; detached persistence snapshots may omit it. */

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return value != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const UiCanvasDocumentStateId &) const noexcept = default;
    };

    /** @brief Creates one descriptor-backed primitive at a stable sibling position. */
    struct UiCanvasCreateElement final {
        Runtime::Ui::UiElementId id;
        Runtime::Ui::UiElementId parent;
        Runtime::Ui::UiElementId before; /**< Invalid appends after existing children. */
        Runtime::Ui::UiElementKind kind{Runtime::Ui::UiElementKind::Panel};
    };

    /** @brief Moves one subtree; invalid before appends, and canvas roots cannot move. */
    struct UiCanvasMoveElement final {
        Runtime::Ui::UiElementId element;
        Runtime::Ui::UiElementId parent;
        Runtime::Ui::UiElementId before;
    };

    /** @brief Replaces the canonical typed presentation record; absence explicitly restores legacy defaults. */
    struct UiCanvasSetPresentation final {
        Runtime::Ui::UiElementId element;
        std::optional<Runtime::Ui::UiElementPresentation> presentation;
    };

    /** @brief Revision-checked semantic hierarchy or presentation operation. */
    using UiCanvasElementCommand = std::variant<UiCanvasCreateElement, UiCanvasMoveElement, UiCanvasSetPresentation>;

    /** @brief One cached hierarchy row; semantic order comes exclusively from the document. */
    struct UiCanvasHierarchyRow final {
        Runtime::Ui::UiElementId element;
        Runtime::Ui::UiElementId parent;
        std::size_t depth{};
        std::string label;
    };

    /** @brief Registered project theme shown in the inspector's theme picker. */
    struct UiInspectorTheme final {
        Runtime::Ui::RuntimeStyleAssetId id;
        std::string label;
    };
}  // namespace Horo::Editor
