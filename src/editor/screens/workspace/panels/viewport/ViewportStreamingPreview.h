#pragma once

#include "Horo/Math/SceneMath.h"

#include <imgui.h>

namespace Horo {
    struct Error;
}

namespace Horo::Editor {
    struct EditorGuiContext;
    struct EditorViewportCamera;
    struct WorldStreamingPreviewGeometry;
    struct WorldViewportBinding;

    /** @brief Borrows the active world binding and independently prepared preview for one draw. */
    struct ViewportStreamingPreviewView {
        const WorldViewportBinding &binding;
        const EditorViewportCamera &camera;
        const WorldStreamingPreviewGeometry *geometry{};
        const Error *error{};
    };

    /** @brief Draws bounded immutable cell evidence only against the exact active-world view.
     * @param drawList Destination overlay.
     * @param origin Logical viewport origin.
     * @param extent Logical viewport dimensions.
     * @param view Current viewport binding, camera and available preview evidence.
     * @param context Borrowed GUI services.
     * @param depthRange Active backend's clip-depth convention.
     */
    void DrawViewportStreamingPreview(ImDrawList &drawList, ImVec2 origin, ImVec2 extent, const ViewportStreamingPreviewView &view,
                                      const EditorGuiContext &context, Math::ClipDepthRange depthRange);
}  // namespace Horo::Editor
