#pragma once

/** @file UiCanvasWorkspaceDocument.h
 * @brief Immutable document projection for the UI Canvas renderer and inspector.
 */

#include "Horo/Assets/AssetRegistryRevision.h"
#include "Horo/Editor/UiCanvasEditTypes.h"
#include "Horo/Runtime/Ui/UiDiagnostics.h"
#include "Horo/Runtime/Ui/UiDocument.h"
#include "Horo/Runtime/Ui/UiFocusGraph.h"
#include "editor/ui/UiCanvasPreviewTypes.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Horo::Editor {
    struct DocumentRecoveryRecord;

    /** @brief Workspace-only preview session and its correlated immutable layout result or typed diagnostic. */
    struct UiCanvasPreviewPresentation final {
        UiCanvasPreviewState state;
        std::optional<UiCanvasPreview> layout;
        std::optional<UiCanvasPreviewBox> selectedLayout;
        std::size_t selectedFocusPosition{}; /**< One-based position in the cached initial focus order, zero when excluded. */
        Runtime::Ui::UiFocusNeighborLinks selectedSpatialNeighbors; /**< Automatic directions from the current preview selection. */
        std::optional<Error> diagnostic;
        std::optional<Runtime::Ui::UiDiagnosticRecord> problem;
        Runtime::Ui::UiStylePropertyId problemStyleProperty;

        /** @brief Returns the typed navigation target, or an invalid ID for unscoped or malformed evidence. */
        [[nodiscard]] Runtime::Ui::UiElementId ProblemElement() const noexcept {
            if (!problem || problem->correlationCount > problem->correlation.size())
                return {};
            for (std::size_t i = 0; i < problem->correlationCount; ++i) {
                const auto &field = problem->correlation[i];
                if (field.key == Runtime::Ui::UiDiagnosticCorrelationKey::Element)
                    if (const auto *element = std::get_if<Runtime::Ui::UiElementId>(&field.value))
                        return *element;
            }
            return {};
        }
    };

    /** @brief Cached immutable hierarchy presentation; no source data is rebuilt during drawing. */
    struct UiCanvasWorkspaceDocument final {
        DocumentIdentity identity;
        UiCanvasDocumentStateId state;
        Runtime::Ui::UiElementId root;
        UiCanvasPreviewPresentation preview;
        Runtime::Ui::UiElementId selection;
        std::uint64_t selectionRevision{1};
        Assets::AssetRegistryRevision inspectorAssets;
        Runtime::Ui::RuntimeStyleGeneration inspectorStyles;
        std::uint64_t inspectorResourcePublication{};
        std::shared_ptr<const std::vector<UiInspectorTheme>> inspectorThemes;
        Runtime::Ui::RuntimeStyleAssetId inspectorTheme;
        bool inspectorStylePending{};
        Runtime::Ui::UiDocumentRevision documentRevision;
        std::optional<Runtime::Ui::UiDocumentElement> selectedElement;
        std::vector<UiCanvasHierarchyRow> rows;
        std::string search;
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
        std::optional<Error> diagnostic;
        bool canUndo{};
        bool canRedo{};
        bool dirty{};
    };
}  // namespace Horo::Editor
