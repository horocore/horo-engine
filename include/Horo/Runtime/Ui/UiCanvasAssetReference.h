#pragma once

/** @file UiCanvasAssetReference.h @brief Durable scene reference to an authored UI canvas. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Runtime/Ui/UiIdentity.h"

#include <string_view>

namespace Horo::Runtime::Ui {
    /** @brief Registry type of a cooked Runtime UI document referenced by an authored Scene. */
    inline constexpr std::string_view UiDocumentAssetTypeName = "runtime.ui.document";

    /** @brief Stable scene/component reference to one canvas asset and expected authored identity. */
    struct UiCanvasAssetReference final {
        Assets::AssetId asset;              /**< Asset containing the cooked document. */
        UiDocumentId document;              /**< Expected stable document identity. */
        UiCanvasId canvas;                  /**< Canvas selected inside the document. */
        UiDocumentRevision minimumRevision; /**< Oldest authored revision accepted by the scene. */
        /** @brief Compares serialized reference evidence. @return Structural ordering and equality. */
        [[nodiscard]] auto operator<=>(const UiCanvasAssetReference &) const noexcept = default;
    };

    /** @brief Validates a serialized scene/component canvas reference. @param reference Reference to inspect.
     * @return Success or a typed reference error.
     */
    [[nodiscard]] Result<void> ValidateUiCanvasAssetReference(const UiCanvasAssetReference &reference);
}  // namespace Horo::Runtime::Ui
