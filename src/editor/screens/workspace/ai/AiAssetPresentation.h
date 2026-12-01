#pragma once

/** @file AiAssetPresentation.h @brief Document route and icon lookup for registered AI asset types. */

#include <cstdint>
#include <string_view>

namespace Horo::Editor::Ui {
    enum class UiIcon : std::uint8_t;
}

namespace Horo::Editor {
    enum class DocumentKind : std::uint8_t;

    /** @brief Document route and presentation for a registered AI source family. */
    struct AiAssetPresentation final {
        std::string_view type;
        DocumentKind route;
        Ui::UiIcon icon;
    };

    /** @brief Resolves the presentation record for a canonical registered AI asset type. */
    [[nodiscard]] const AiAssetPresentation *FindAiAssetPresentation(std::string_view type) noexcept;
}  // namespace Horo::Editor
