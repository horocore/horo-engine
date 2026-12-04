#pragma once

/** @file ViewportAssetDropInteraction.h @brief Scene viewport drag presentation and placement intents. */

#include "editor/screens/workspace/assets/AssetSceneDropRequest.h"

#include <variant>

struct ImDrawList;
struct ImGuiPayload;

namespace Horo::Editor {
    class ILocalizationService;
    struct ViewportSurfaceLayout;

    /** @brief Withdraws a placement preview already submitted by the viewport. */
    struct ViewportCancelAssetPlacement final {};

    /** @brief Detached placement request for the current Scene document and pointer position. */
    struct ViewportAssetPlacement final {
        enum class Action {
            Preview,
            Deliver
        };

        Action action{Action::Preview};
        AssetSceneDropRequest request;
    };

    /** @brief At most one action for the workspace asset placement owner. */
    using ViewportAssetDropIntent = std::variant<std::monostate, ViewportCancelAssetPlacement, ViewportAssetPlacement>;

    /** @brief Whether an asset drag consumes viewport input and its detached placement intent. */
    struct ViewportAssetDropResult final {
        bool active{};
        ViewportAssetDropIntent intent;
    };

    /** @brief Tracks only the current viewport drag and its submitted preview. */
    class ViewportAssetDropInteraction final {
    public:
        /** @brief Draws drag feedback and accepts a single placement or cancellation from the current payload.
         * @param drawList Borrowed draw list for the viewport.
         * @param layout Current interactive viewport bounds, with both axes positive.
         * @param documentRevision Current Scene revision for the detached request.
         * @param depthRange Clip-depth convention of the bound viewport renderer.
         * @param localization Borrowed localization catalog for drag feedback.
         * @return Input activity and the optional action for the workspace.
         * @pre The interactive viewport item has been submitted in the current window.
         */
        [[nodiscard]] ViewportAssetDropResult Accept(ImDrawList &drawList, const ViewportSurfaceLayout &layout,
                                                     DocumentRevision documentRevision, Math::ClipDepthRange depthRange,
                                                     const ILocalizationService &localization);

        /** @brief Withdraws a previously submitted placement preview once.
         * @return Cancellation intent when a preview was active.
         */
        [[nodiscard]] ViewportAssetDropIntent CancelPreview() noexcept;

    private:
        [[nodiscard]] ViewportAssetDropResult HandlePayload(const ImGuiPayload *accepted, ImDrawList &drawList,
                                                            const ViewportSurfaceLayout &layout, DocumentRevision documentRevision,
                                                            Math::ClipDepthRange depthRange, const ILocalizationService &localization);

        bool previewActive_{};
        bool cancelledDuringDrag_{};
    };
}  // namespace Horo::Editor
