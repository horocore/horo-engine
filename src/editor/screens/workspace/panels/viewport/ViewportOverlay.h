#pragma once

/** @file ViewportOverlay.h @brief Backend-neutral viewport chrome and unavailable-surface presentation. */

#include "editor/project_model/EditorTransformTool.h"
#include "editor/core/project_model/EditorViewportCamera.h"

#include <cstddef>
#include <cstdint>
#include <imgui.h>
#include <optional>

namespace Horo::Editor {
    class ILocalizationService;
    enum class EditorViewportAxisView : std::uint8_t;

    namespace Theme {
        struct Fonts;
    }

    /** @brief Backend-independent state presented by the viewport overlay. */
    struct ViewportOverlayState {
        EditorViewportCamera camera;
        EditorTransformTool tool{EditorTransformTool::Select};
        bool gridVisible{true};
        bool canFocusSelection{false};
        std::size_t objectCount{};
        std::optional<std::size_t> vertexCount;
        std::optional<std::size_t> triangleCount;
        bool canReviewWithAgent{};
    };

    /** @brief One user intent from the viewport controls. */
    struct ViewportOverlayAction {
        std::optional<Runtime::CameraProjection> projection;
        std::optional<EditorTransformTool> tool;
        std::optional<EditorViewportAxisView> axisView;
        bool toggleGrid{};
        bool focusSelection{};
        bool reviewWithAgent{};
    };

    /** @brief Toolbar rows shared by transform controls, navigation options and pointer admission. */
    struct ViewportToolbarLayout {
        ImVec2 toolsPosition;
        ImVec2 optionsPosition;
        float bottom{};
    };

    /** @brief Places options directly below the tools, including their wrapped row in narrow viewports. */
    [[nodiscard]] ViewportToolbarLayout ResolveViewportToolbar(ImVec2 origin, ImVec2 size);

    /** @brief Measured footer slots shared by viewport statistics and actions. */
    struct ViewportStatusRowLayout {
        ImVec2 objectsPosition;
        float objectsWidth{};
        ImVec2 actionsPosition;
        float actionsWidth{};
        float height{};
    };

    /** @brief Reserves the object badge first, then gives remaining row space to viewport actions. */
    [[nodiscard]] ViewportStatusRowLayout ResolveViewportStatusRow(ImVec2 origin, ImVec2 size, std::size_t objectCount,
                                                                   const ILocalizationService &localization);

    /** @brief Draws responsive viewport chrome from the current frame.
     * @param origin Screen position in GUI logical pixels.
     * @param size Visible viewport extent in GUI logical pixels.
     * @param state Borrowed camera and tool presentation values.
     * @param fonts Borrowed fonts for the current frame.
     * @param localization Borrowed localization service for the current frame.
     * @return Detached control actions from this draw.
     */
    [[nodiscard]] ViewportOverlayAction DrawViewportOverlay(ImVec2 origin, ImVec2 size, const ViewportOverlayState &state,
                                                            const Theme::Fonts &fonts, const ILocalizationService &localization);

    /** @brief Draws the gradient and perspective grid shown before a Scene image is available.
     * @param drawList Borrowed draw list for the current frame.
     * @param origin Screen position in GUI logical pixels.
     * @param size Visible viewport extent in GUI logical pixels.
     */
    void DrawViewportPlaceholder(ImDrawList &drawList, ImVec2 origin, ImVec2 size);

    /** @brief Draws the localized unavailable-renderer message in the current viewport window.
     * @param origin Screen position in GUI logical pixels.
     * @param size Visible viewport extent in GUI logical pixels.
     * @param localization Borrowed localization service for the current frame.
     */
    void DrawViewportMissingRendererMessage(ImVec2 origin, ImVec2 size, const ILocalizationService &localization);
}  // namespace Horo::Editor
