#pragma once

/** @file ViewportPanelRenderSupport.h
 * @brief Private render-surface and localization fixtures shared by one viewport test target.
 */
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/renderer/EditorViewportSurface.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Horo::Editor::Tests::ViewportRenderSupport {
    /** @brief Retain stable text for actual ImGui controls without a project catalog dependency. */
    class TestLocalization final : public Horo::Editor::ILocalizationService {
    public:
        [[nodiscard]] const std::string &Get(const std::string_view, const std::string_view localKey) const override {
            std::string_view value = localKey;
            if (localKey == "workspace.viewport.object_count") {
                value = "{} objects";
            } else if (localKey == "workspace.viewport.review_with_agent") {
                value = "Review with AI";
            }
            const auto [entry, inserted] = values_.try_emplace(std::string(localKey), value);
            static_cast<void>(inserted);
            return entry->second;
        }

        /** @brief Confirms the review control participated in the draw without instrumenting each frame. */
        [[nodiscard]] bool RequestedReviewLabel() const {
            return values_.contains("workspace.viewport.review_with_agent");
        }

    private:
        mutable std::unordered_map<std::string, std::string> values_;
    };

    /** @brief Supply only the viewport texture surface and capture neutral renderer requests; no UI behavior is mocked. */
    class FakeViewportSurface final : public Horo::Editor::IEditorViewportSurface {
    public:
        void RequestExtent(const Horo::Editor::EditorViewportExtent extent) noexcept override {
            requestedExtent = extent;
        }

        void RequestGrid(const Horo::Editor::EditorViewportGridOptions &options) noexcept override {
            gridOptions = options;
        }

        void RequestLightVisualizer(const Horo::Editor::EditorViewportLightVisualizerOptions &options) noexcept override {
            lightVisualizerOptions = options;
        }

        [[nodiscard]] Horo::Math::ClipDepthRange ClipDepthRange() const noexcept override {
            return depthRange;
        }

        [[nodiscard]] Horo::Editor::EditorViewportTextureView TextureView() const noexcept override {
            return Horo::Editor::EditorViewportTextureView{
                .textureId = textureId,
                .u0 = 0.25F,
                .v0 = 0.75F,
                .u1 = 0.75F,
                .v1 = 0.25F,
            };
        }

        [[nodiscard]] bool IsReady() const noexcept override {
            return ready;
        }

        Result<void> RequestColorAccessibilityPreview(const std::optional<Accessibility::ColorblindSettings> &) override {
            return Result<void>::Success();
        }

        bool ready{true};
        Horo::Editor::EditorViewportExtent requestedExtent{};
        Horo::Editor::EditorViewportGridOptions gridOptions{};
        Horo::Editor::EditorViewportLightVisualizerOptions lightVisualizerOptions{};
        Horo::Math::ClipDepthRange depthRange{Horo::Math::ClipDepthRange::ZeroToOne};
        static constexpr std::uintptr_t textureId = 42;
    };
}  // namespace Horo::Editor::Tests::ViewportRenderSupport
