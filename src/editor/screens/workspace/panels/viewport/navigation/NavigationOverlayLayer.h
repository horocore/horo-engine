#pragma once
/** @file NavigationOverlayLayer.h
 * @brief Presentation-only navigation controls and bounded neutral geometry drawing.
 */
#include "Horo/Editor/NavigationOverlayFilter.h"
#include "Horo/Math/SceneMath.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <imgui.h>
#include <memory>
#include <string>
#include <vector>

namespace Horo::Editor {
    struct EditorViewportCamera;
    class ILocalizationService;
    struct NavigationOverlayScene;
    struct NavigationViewportAccess;
    class NavigationViewportSnapshot;

    namespace Theme {
        struct Fonts;
    }

    /** @brief Fixed-size projected polygon or segment after clipping; no per-frame allocation. */
    struct ProjectedNavigationOverlay final {
        std::array<Math::Vec2, 12> points{};
        std::size_t count{};
    };

    /** @brief Clips owned world geometry against all six planes before perspective division.
     * @param primitive Owned line or triangle. @param matrix Canonical peer view-projection matrix.
     * @param origin Viewport pixel origin. @param extent Positive finite pixel extent.
     * @param depth Peer clip-depth convention. @return Empty when invisible or invalid, otherwise bounded pixel geometry.
     */
    [[nodiscard]] ProjectedNavigationOverlay ProjectNavigationOverlay(const NavigationOverlayPrimitive &primitive, const Math::Mat4 &matrix,
                                                                      Math::Vec2 origin, Math::Vec2 extent,
                                                                      Math::ClipDepthRange depth) noexcept;

    /** @brief Borrowed immutable presentation inputs, valid only for the current viewport draw. */
    struct NavigationOverlayFrame final {
        const std::filesystem::path &projectRoot;
        const std::filesystem::path &scenePath;
        const EditorViewportCamera &camera;
        ImVec2 origin;
        ImVec2 size;
        Math::ClipDepthRange depthRange;
        const Theme::Fonts &fonts;
        const ILocalizationService &localization;
        bool dirty{};
    };

    /** @brief Panel-owned visibility and identity choices; no provider memory survives a draw. */
    class NavigationOverlayLayer final {
    public:
        /** @brief Starts with no geometry interest until the viewport owner enables it. */
        NavigationOverlayLayer() = default;

        /** @brief Captures explicit initial viewport interest without granting runtime or bake authority.
         * @param visible Whether this viewport initially requests geometry.
         */
        explicit NavigationOverlayLayer(bool visible) : visible_(visible) {}

        /** @brief Queries memory-only owner projection, then draws clipped geometry and shared controls.
         * @param access Explicit host capability, outliving attachment.
         * @param frame Current immutable inputs; no reference is retained after return.
         */
        void Draw(const NavigationViewportAccess &access, const NavigationOverlayFrame &frame);

        /** @brief Whether the options button or popup owns pointer interaction this frame. @return Presentation capture. */
        [[nodiscard]] bool CapturesPointer() const noexcept {
            return capturesPointer_;
        }

    private:
        /** @brief Cached stable identity label, recomputed only on publication replacement. */
        struct Choice final {
            std::uint64_t value{};
            std::string label;
        };

        /** @brief Caches bounded identity choices only when immutable Scene evidence changes. @param scene Exact Scene. */
        void Choices(const NavigationOverlayScene &scene);
        /** @brief Draws shared localized filter controls. @param fonts Viewport fonts. @param localization Current localization. */
        void Controls(const Theme::Fonts &fonts, const ILocalizationService &localization);
        /** @brief Applies the selected stable identity to its typed presentation filter.
         * @param field Identity field index in the bounded profile/area/surface choice arrays.
         */
        void ApplyIdentityFilter(std::size_t field);
        /** @brief Renders one localized identity choice and commits only its presentation filter.
         * @param fonts Viewport fonts. @param localization Current localization.
         * @param field Bounded identity field index. @param key Localized field key.
         */
        void IdentityControl(const Theme::Fonts &fonts, const ILocalizationService &localization, std::size_t field, const char *key);
        /** @brief Draws localized geometry-interest choices without retaining snapshot leases.
         * @param access Explicit owner capability. @param snapshot Current independent geometry.
         * @param scene Matched Scene or absence. @param frame Current immutable presentation inputs.
         * @param frameLimited Whether the independent frame inspection/draw budget omitted geometry.
         */
        void DrawOptions(const NavigationViewportAccess &access, const std::shared_ptr<const NavigationViewportSnapshot> &snapshot,
                         const NavigationOverlayScene *scene, const NavigationOverlayFrame &frame, bool frameLimited);
        NavigationOverlayFilter filter_;
        std::array<std::vector<Choice>, 3> choices_;
        std::array<int, 3> selected_{};
        std::weak_ptr<const NavigationViewportSnapshot> observed_;
        std::filesystem::path scenePath_;
        bool capturesPointer_{};
        bool visible_{};
        bool prepared_{};
    };
}  // namespace Horo::Editor
