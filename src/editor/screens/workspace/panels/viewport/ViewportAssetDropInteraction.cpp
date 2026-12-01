#include "ViewportAssetDropInteraction.h"

#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "ViewportSurfacePresentation.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Copies the fixed-size process-local payload before consulting its typed policy. */
        [[nodiscard]] std::optional<AssetSceneDragPayload> ReadAssetPayload(const ImGuiPayload *payload) {
            if (payload == nullptr || !payload->IsDataType(AssetSceneDragPayloadType) || payload->Data == nullptr ||
                payload->DataSize != sizeof(AssetSceneDragPayload))
                return std::nullopt;
            AssetSceneDragPayload result;
            std::memcpy(&result, payload->Data, sizeof(result));
            if (result.assetId.back() != '\0' || result.assetType.back() != '\0')
                return std::nullopt;
            return result;
        }

        /** @brief Positions the asset placement hint with a valid clamp interval even when the viewport is very narrow. */
        void DrawAssetPlacementHint(ImDrawList &drawList, const ViewportSurfaceLayout &layout, const ImVec2 pointer,
                                    const ILocalizationService &localization) {
            const auto &hint = localization.GetScoped("editor", "workspace.viewport", "asset_drop_hint");
            const ImVec2 hintSize = ImGui::CalcTextSize(hint.c_str());
            const ImVec2 inset{layout.origin.x + 8.0F, layout.origin.y + 8.0F};
            const ImVec2 latest{std::max(inset.x, layout.origin.x + layout.width - hintSize.x - 20.0F),
                                std::max(inset.y, layout.origin.y + layout.height - hintSize.y - 16.0F)};
            const ImVec2 hintMin{std::clamp(pointer.x + 14.0F, inset.x, latest.x), std::clamp(pointer.y + 18.0F, inset.y, latest.y)};
            drawList.AddRectFilled(hintMin, {hintMin.x + hintSize.x + 12.0F, hintMin.y + hintSize.y + 8.0F}, Theme::U32(Theme::Bg0()),
                                   Theme::Layout::Radius);
            drawList.AddText({hintMin.x + 6.0F, hintMin.y + 4.0F}, Theme::U32(Theme::Text()), hint.c_str());
        }
    }  // namespace

    /** @copydoc ViewportAssetDropInteraction::Accept */
    ViewportAssetDropResult ViewportAssetDropInteraction::Accept(ImDrawList &drawList, const ViewportSurfaceLayout &layout,
                                                                 const DocumentRevision documentRevision,
                                                                 const Math::ClipDepthRange depthRange,
                                                                 const ILocalizationService &localization) {
        if (ImGui::GetDragDropPayload() == nullptr)
            cancelledDuringDrag_ = false;
        if (!ImGui::BeginDragDropTarget())
            return {.intent = CancelPreview()};
        const auto *accepted = ImGui::AcceptDragDropPayload(AssetSceneDragPayloadType, ImGuiDragDropFlags_AcceptBeforeDelivery |
                                                                                           ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
        auto result = HandlePayload(accepted, drawList, layout, documentRevision, depthRange, localization);
        ImGui::EndDragDropTarget();
        return result;
    }

    /** @copydoc ViewportAssetDropInteraction::CancelPreview */
    ViewportAssetDropIntent ViewportAssetDropInteraction::CancelPreview() noexcept {
        if (!previewActive_)
            return {};
        previewActive_ = false;
        return ViewportCancelAssetPlacement{};
    }

    /** @brief Translates the current payload into placement evidence and consumes drag input when recognized. */
    ViewportAssetDropResult ViewportAssetDropInteraction::HandlePayload(const ImGuiPayload *accepted, ImDrawList &drawList,
                                                                        const ViewportSurfaceLayout &layout,
                                                                        const DocumentRevision documentRevision,
                                                                        const Math::ClipDepthRange depthRange,
                                                                        const ILocalizationService &localization) {
        const auto payload = ReadAssetPayload(accepted);
        if (!payload)
            return {.intent = CancelPreview()};

        const auto policy = EvaluateAssetSceneDrop(*payload);
        drawList.AddRect(layout.origin, {layout.origin.x + layout.width, layout.origin.y + layout.height},
                         Theme::U32(policy.canInstantiate ? Theme::Accent() : Theme::Err()), 3.0F, 0, 2.0F);
        if (!policy.canInstantiate)
            return {.active = true, .intent = CancelPreview()};

        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            cancelledDuringDrag_ = true;
            return {.active = true, .intent = CancelPreview()};
        }
        if (cancelledDuringDrag_)
            return {.active = true};

        const ImVec2 pointer = ImGui::GetMousePos();
        const bool delivered = accepted->IsDelivery();
        DrawAssetPlacementHint(drawList, layout, pointer, localization);
        ViewportAssetPlacement placement{
            .action = delivered ? ViewportAssetPlacement::Action::Deliver : ViewportAssetPlacement::Action::Preview,
            .request = {.assetId = payload->assetId.data(),
                        .assetType = payload->assetType.data(),
                        .absoluteAssetPath = payload->absolutePath.data(),
                        .parent = std::nullopt,
                        .target = AssetSceneDropTarget::Viewport,
                        .normalizedX = std::clamp((pointer.x - layout.origin.x) / layout.width, 0.0F, 1.0F),
                        .normalizedY = std::clamp((pointer.y - layout.origin.y) / layout.height, 0.0F, 1.0F),
                        .aspect = layout.width / layout.height,
                        .depthRange = depthRange,
                        .documentRevision = documentRevision,
                        .fence = payload->fence},
        };
        previewActive_ = !delivered;
        return {.active = true, .intent = std::move(placement)};
    }
}  // namespace Horo::Editor
