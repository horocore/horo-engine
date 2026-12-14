#pragma once
/** @file FoliagePaletteView.h @brief Foliage palette drawing over an immutable terrain frame. */
#include "Horo/Editor/Localization/LocalizedGui.h"

#include <cstdint>
#include <imgui.h>

namespace Horo::Editor {
    struct EditorGuiContext;
    struct FoliagePaletteItem;
    class FoliagePaletteModel;

    /** @brief Catalog scope shared by the workspace panel and its foliage view. */
    inline constexpr GuiLocalizationScope kFoliagePaletteText{"workspace"};

    /** @brief Palette and capabilities borrowed from the current workspace frame. */
    struct FoliagePaletteFrame final {
        const FoliagePaletteModel *palette{}; /**< Null when no current terrain is available. */
        bool canEdit{};
        bool canCreate{};
    };

    /** @brief Explicit interaction the workspace can route for the displayed terrain. */
    enum class FoliagePaletteAction : std::uint8_t {
        None,
        Refresh,
        ChooseType,
        CreateType,
        CreateLayers
    };

    /** @brief One interaction produced during a palette draw. */
    struct FoliagePaletteIntent final {
        FoliagePaletteAction action{};
        const FoliagePaletteItem *type{}; /**< ChooseType borrows one row until the owner next changes the palette. */
    };

    /** @brief Draws the palette's activity bar icon.
     * @param draw Activity bar draw list. @param position Icon origin.
     * @param size Icon bounds. @param color Resolved activity state color. */
    void DrawFoliagePaletteIcon(ImDrawList *draw, const ImVec2 &position, const ImVec2 &size, ImU32 color);

    /** @brief Draws the read-only palette and captures one interaction for the workspace.
     * @param position Panel origin. @param size Panel bounds. @param frame Owner-captured palette and capabilities.
     * @param context Theme and localization services. @return One interaction, or None without user input. */
    [[nodiscard]] FoliagePaletteIntent DrawFoliagePalette(const ImVec2 &position, const ImVec2 &size, const FoliagePaletteFrame &frame,
                                                          const EditorGuiContext &context);
}  // namespace Horo::Editor
