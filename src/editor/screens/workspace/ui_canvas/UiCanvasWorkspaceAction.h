#pragma once

/** @file UiCanvasWorkspaceAction.h
 * @brief An editor gesture with the document and resource evidence shown at the time of input.
 */

#include "Horo/Assets/AssetRegistryRevision.h"
#include "Horo/Editor/UiCanvasEditTypes.h"
#include "Horo/Runtime/Ui/UiStyle.h"
#include "editor/ui/UiCanvasPreviewTypes.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace Horo::Editor {
    struct DocumentRecoveryRecord;

    /** @brief Actions emitted by the Canvas view and its embedded inspector. */
    enum class UiCanvasActionKind : std::uint8_t {
        None,
        Select,
        Create,
        Move,
        Search,
        Undo,
        Redo,
        Save,
        ApplyPresentation,
        SelectTheme,
        UpdatePreview,
        CommitLayout,
        Reload,
        Recover,
        DiscardRecovery,
        Count
    };

    /** @brief Owned action payload written during a draw and borrowed during synchronous workspace dispatch. */
    struct UiCanvasWorkspaceAction final {
        UiCanvasActionKind kind{UiCanvasActionKind::None};
        DocumentInstanceId document;
        UiCanvasDocumentStateId state;
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
        Runtime::Ui::UiElementId element;
        Runtime::Ui::UiElementKind elementKind{Runtime::Ui::UiElementKind::Panel};
        std::optional<UiCanvasPreviewState> preview;
        Runtime::Ui::UiLogicalPoint layoutDelta;
        std::optional<UiCanvasMoveElement> move;
        std::optional<UiCanvasSetPresentation> presentation;
        std::uint64_t selectionRevision{};
        Runtime::Ui::UiDocumentRevision documentRevision;
        Assets::AssetRegistryRevision assets;
        Runtime::Ui::RuntimeStyleGeneration styles;
        std::uint64_t resourcePublication{};
        Runtime::Ui::RuntimeStyleAssetId theme;
        std::optional<std::string> search;
    };
}  // namespace Horo::Editor
