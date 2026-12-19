#include "ViewportOverlay.h"

#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/core/project_model/EditorViewportAxisView.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>

namespace Horo::Editor {
    namespace {
        constexpr float ControlHeight = 28.0F;
        constexpr float ControlGap = 4.0F;
        constexpr float ToolGap = 4.0F;
        constexpr float TopInset = 10.0F;
        constexpr float SideInset = 10.0F;
        constexpr float ButtonWidth = 30.0F;

        enum class OverlayGlyph {
            Select,
            Move,
            Rotate,
            Scale,
            Focus,
            Grid
        };

        /** @brief Draws the four directional arrows of the move tool. */
        void DrawMoveGlyph(ImDrawList &drawList, const ImVec2 center, const ImU32 color, const float stroke) {
            drawList.AddLine({center.x - 6.4F, center.y}, {center.x + 6.4F, center.y}, color, stroke);
            drawList.AddLine({center.x, center.y - 6.4F}, {center.x, center.y + 6.4F}, color, stroke);
            drawList.AddTriangleFilled({center.x + 8.0F, center.y}, {center.x + 4.0F, center.y - 2.4F}, {center.x + 4.0F, center.y + 2.4F},
                                       color);
            drawList.AddTriangleFilled({center.x - 8.0F, center.y}, {center.x - 4.0F, center.y - 2.4F}, {center.x - 4.0F, center.y + 2.4F},
                                       color);
            drawList.AddTriangleFilled({center.x, center.y - 8.0F}, {center.x - 2.4F, center.y - 4.0F}, {center.x + 2.4F, center.y - 4.0F},
                                       color);
            drawList.AddTriangleFilled({center.x, center.y + 8.0F}, {center.x - 2.4F, center.y + 4.0F}, {center.x + 2.4F, center.y + 4.0F},
                                       color);
            drawList.AddCircleFilled(center, 1.7F, color);
        }

        /** @brief Draws the curved arrow of the rotate tool. */
        void DrawRotateGlyph(ImDrawList &drawList, const ImVec2 center, const ImU32 color, const float stroke) {
            constexpr float start = -0.60F;
            constexpr float end = 4.20F;
            drawList.PathArcTo(center, 6.4F, start, end, 24);
            drawList.PathStroke(color, 0, stroke);
            const ImVec2 tip{center.x + 6.4F * std::cos(end), center.y + 6.4F * std::sin(end)};
            const ImVec2 tangent{-std::sin(end), std::cos(end)};
            const ImVec2 radial{std::cos(end), std::sin(end)};
            const ImVec2 base{tip.x - tangent.x * 3.6F, tip.y - tangent.y * 3.6F};
            drawList.AddLine(tip, {base.x + radial.x * 2.08F, base.y + radial.y * 2.08F}, color, stroke);
            drawList.AddLine(tip, {base.x - radial.x * 2.08F, base.y - radial.y * 2.08F}, color, stroke);
        }

        void DrawGlyph(ImDrawList &drawList, const OverlayGlyph glyph, const ImVec2 center, const ImU32 color) {
            constexpr float stroke = 1.4F;
            switch (glyph) {
                case OverlayGlyph::Select: {
                    const std::array points{ImVec2{center.x - 5.6F, center.y - 7.2F}, ImVec2{center.x + 5.6F, center.y - 1.0F},
                                            ImVec2{center.x + 1.0F, center.y + 1.0F}, ImVec2{center.x + 3.2F, center.y + 6.4F},
                                            ImVec2{center.x, center.y + 7.2F},        ImVec2{center.x - 2.4F, center.y + 1.6F},
                                            ImVec2{center.x - 5.6F, center.y + 4.8F}};
                    drawList.AddConvexPolyFilled(points.data(), static_cast<int>(points.size()), color);
                    break;
                }
                case OverlayGlyph::Move:
                    DrawMoveGlyph(drawList, center, color, stroke);
                    break;
                case OverlayGlyph::Rotate:
                    DrawRotateGlyph(drawList, center, color, stroke);
                    break;
                case OverlayGlyph::Scale:
                    drawList.AddRect({center.x - 5.6F, center.y - 1.0F}, {center.x + 1.0F, center.y + 5.6F}, color, 0.0F, 0, stroke);
                    drawList.AddLine({center.x - 1.0F, center.y + 1.0F}, {center.x + 5.6F, center.y - 5.6F}, color, stroke);
                    drawList.AddLine({center.x + 1.6F, center.y - 6.4F}, {center.x + 6.4F, center.y - 6.4F}, color, stroke);
                    drawList.AddLine({center.x + 6.4F, center.y - 6.4F}, {center.x + 6.4F, center.y - 1.6F}, color, stroke);
                    break;
                case OverlayGlyph::Focus:
                    for (const float x : {-1.0F, 1.0F}) {
                        for (const float y : {-1.0F, 1.0F}) {
                            const ImVec2 corner{center.x + x * 6.4F, center.y + y * 6.4F};
                            drawList.AddLine(corner, {corner.x - x * 4.0F, corner.y}, color, stroke);
                            drawList.AddLine(corner, {corner.x, corner.y - y * 4.0F}, color, stroke);
                        }
                    }
                    drawList.AddRect({center.x - 2.0F, center.y - 2.0F}, {center.x + 2.0F, center.y + 2.0F}, color, 0.0F, 0, 1.3F);
                    break;
                case OverlayGlyph::Grid:
                    for (int x = 0; x < 2; ++x)
                        for (int y = 0; y < 2; ++y)
                            drawList.AddRect({center.x - 5.6F + static_cast<float>(x) * 6.4F,
                                              center.y - 5.6F + static_cast<float>(y) * 6.4F},
                                             {center.x - 1.6F + static_cast<float>(x) * 6.4F,
                                              center.y - 1.6F + static_cast<float>(y) * 6.4F},
                                             color, 0.0F, 0, 1.4F);
                    break;
            }
        }

        [[nodiscard]] bool DrawOverlayButton(const char *id, const ImVec2 position, const OverlayGlyph glyph, const bool selected,
                                             const bool enabled, const char *tooltip, const Theme::Fonts &fonts) {
            ImDrawList &drawList = *ImGui::GetWindowDrawList();
            const ImVec2 end{position.x + ButtonWidth, position.y + ControlHeight};
            ImGui::SetCursorScreenPos(position);
            ImGui::BeginDisabled(!enabled);
            const bool clicked = ImGui::InvisibleButton(id, {ButtonWidth, ControlHeight});
            const bool hovered = ImGui::IsItemHovered();
            ImGui::EndDisabled();
            ImVec4 surface = hovered && enabled ? Theme::Hover() : Theme::Bg2();
            if (selected)
                surface = Theme::Mix(Theme::Bg2(), Theme::Accent(), 0.20F);
            drawList.AddRectFilled(position, end, Theme::U32(surface), 5.0F);
            ImVec4 glyphColor = selected ? Theme::Accent() : Theme::Text();
            if (!enabled)
                glyphColor = Theme::Muted();
            DrawGlyph(drawList, glyph, {position.x + ButtonWidth * 0.5F, position.y + ControlHeight * 0.5F}, Theme::U32(glyphColor));
            if (hovered && tooltip != nullptr)
                Ui::ShowTooltip(tooltip, &fonts);
            return clicked && enabled;
        }

        struct CompassEndpoint {
            ImVec2 tip;
            float depth;
            std::size_t axis;
            bool positive;
        };

        constexpr std::array CompassColors{IM_COL32(239, 92, 100, 255), IM_COL32(135, 213, 92, 255), IM_COL32(79, 157, 244, 255)};
        constexpr std::array CompassMutedColors{IM_COL32(80, 49, 54, 210), IM_COL32(55, 76, 49, 210), IM_COL32(49, 66, 88, 210)};
        constexpr std::array CompassLabels{'X', 'Y', 'Z'};

        /** @brief Draws axis endpoint markers in their depth-sorted order. */
        void DrawCompassMarkers(ImDrawList &drawList, const std::array<CompassEndpoint, 6> &endpoints) {
            for (const CompassEndpoint &endpoint : endpoints) {
                const bool front = endpoint.depth >= 0.0F;
                if (!endpoint.positive) {
                    drawList.AddCircleFilled(endpoint.tip, front ? 6.0F : 5.0F,
                                             front ? CompassColors[endpoint.axis] : CompassMutedColors[endpoint.axis], 16);
                    continue;
                }
                drawList.AddCircleFilled(endpoint.tip, front ? 10.0F : 8.5F,
                                         front ? CompassColors[endpoint.axis] : CompassMutedColors[endpoint.axis], 24);
                const char label[]{CompassLabels[endpoint.axis], '\0'};
                const ImVec2 textSize = ImGui::CalcTextSize(label);
                drawList.AddText({endpoint.tip.x - textSize.x * 0.5F, endpoint.tip.y - textSize.y * 0.5F},
                                 front ? IM_COL32(17, 23, 29, 255) : IM_COL32(174, 184, 196, 255), label);
            }
        }

        /** @brief Resolves a click against the frontmost axis endpoint under the pointer. */
        [[nodiscard]] std::optional<EditorViewportAxisView> HitTestCompass(const std::array<CompassEndpoint, 6> &endpoints,
                                                                           const ImVec2 pointer) {
            using enum EditorViewportAxisView;
            for (auto it = endpoints.rbegin(); it != endpoints.rend(); ++it) {
                const bool front = it->depth >= 0.0F;
                float radius = front ? 6.0F : 5.0F;
                if (it->positive)
                    radius = front ? 10.0F : 8.5F;
                const float dx = pointer.x - it->tip.x;
                if (const float dy = pointer.y - it->tip.y; dx * dx + dy * dy > radius * radius)
                    continue;
                constexpr std::array views{
                    NegativeX, PositiveX, NegativeY, PositiveY, NegativeZ, PositiveZ,
                };
                return views[it->axis * 2 + (it->positive ? 1U : 0U)];
            }
            return std::nullopt;
        }

        [[nodiscard]] std::optional<EditorViewportAxisView> DrawCompass(ImDrawList &drawList, const ImVec2 origin,
                                                                        const EditorViewportCamera &camera) {
            const auto forward = Math::TryNormalize(camera.target - camera.position);
            if (!forward.HasValue())
                return std::nullopt;
            const auto right = Math::TryNormalize(Math::Cross(forward.Value(), camera.up));
            if (!right.HasValue())
                return std::nullopt;
            const Math::Vec3 up = Math::Cross(right.Value(), forward.Value());
            const Math::Vec3 towardCamera = forward.Value() * -1.0F;
            constexpr std::array axes{Math::Vec3{1.0F, 0.0F, 0.0F}, Math::Vec3{0.0F, 1.0F, 0.0F}, Math::Vec3{0.0F, 0.0F, 1.0F}};
            const ImVec2 center{origin.x, origin.y};

            std::array<CompassEndpoint, 6> endpoints{};
            std::size_t endpointCount = 0;
            for (std::size_t i = 0; i < axes.size(); ++i) {
                for (const float sign : {-1.0F, 1.0F}) {
                    const Math::Vec3 axis = axes[i] * sign;
                    endpoints[endpointCount++] = {
                        .tip = {center.x + Math::Dot(axis, right.Value()) * 29.0F, center.y - Math::Dot(axis, up) * 29.0F},
                        .depth = Math::Dot(axis, towardCamera),
                        .axis = i,
                        .positive = sign > 0.0F,
                    };
                }
            }
            std::ranges::sort(endpoints, [](const CompassEndpoint &lhs, const CompassEndpoint &rhs) {
                return lhs.depth < rhs.depth;
            });
            for (const CompassEndpoint &endpoint : endpoints) {
                const bool front = endpoint.depth >= 0.0F;
                drawList.AddLine(center, endpoint.tip, front ? CompassColors[endpoint.axis] : CompassMutedColors[endpoint.axis],
                                 front ? 2.0F : 1.5F);
            }
            drawList.AddCircleFilled(center, 4.0F, Theme::U32(Theme::Bg2()), 16);
            drawList.AddCircle(center, 4.0F, Theme::U32(Theme::Border()), 16, 1.0F);
            DrawCompassMarkers(drawList, endpoints);
            ImGui::SetCursorScreenPos({center.x - 40.0F, center.y - 40.0F});
            if (!ImGui::InvisibleButton("##Compass", {80.0F, 80.0F}))
                return std::nullopt;
            return HitTestCompass(endpoints, ImGui::GetMousePos());
        }

        void DrawStats(const ImVec2 origin, const ImVec2 size, const ViewportOverlayState &state,
                       const ILocalizationService &localization) {
            const std::string objects =
                std::vformat(localization.Get("editor", "workspace.viewport.object_count"), std::make_format_args(state.objectCount));
            std::string text = objects;
            if (state.vertexCount.has_value())
                text += std::format("  |  {}: {}", localization.Get("editor", "workspace.viewport.vertices"), *state.vertexCount);
            if (state.triangleCount.has_value())
                text += std::format("  |  {}: {}", localization.Get("editor", "workspace.viewport.triangles"), *state.triangleCount);
            const auto row = ResolveViewportStatusRow(origin, size, state.objectCount, localization);
            if (row.objectsWidth <= 0.0F)
                return;
            const ImVec2 min = row.objectsPosition;
            const ImVec2 max{min.x + row.objectsWidth, min.y + row.height};
            const auto &tokens = Theme::GetActiveTokens();
            const auto &metrics = DesignSystem::MetricsFor(tokens, Ui::ComponentSize::Small);
            ImDrawList &drawList = *ImGui::GetWindowDrawList();
            drawList.AddRectFilled(min, max, Theme::U32(Theme::Bg1()), tokens.radii.control);
            drawList.PushClipRect(min, max, true);
            drawList.AddText({min.x + metrics.paddingX, min.y + (row.height - ImGui::GetTextLineHeight()) * 0.5F},
                             Theme::U32(Theme::Muted()), objects.c_str());
            drawList.PopClipRect();
            if (ImGui::IsMouseHoveringRect(min, max))
                Ui::ShowTooltip(text.c_str());
        }

        /** @brief Draws viewport transform tools and reports the selected action. */
        void DrawViewportTools(const ImVec2 origin, const ImVec2 size, const ViewportOverlayState &state, const Theme::Fonts &fonts,
                               const ILocalizationService &localization, ViewportOverlayAction &action) {
            const auto toolbar = ResolveViewportToolbar(origin, size);
            float toolX = toolbar.toolsPosition.x;
            const float toolY = toolbar.toolsPosition.y;
            const std::array tools{EditorTransformTool::Select, EditorTransformTool::Move, EditorTransformTool::Rotate,
                                   EditorTransformTool::Scale};
            const std::array glyphs{OverlayGlyph::Select, OverlayGlyph::Move, OverlayGlyph::Rotate, OverlayGlyph::Scale};
            const std::array keys{"workspace.viewport.tool.select", "workspace.viewport.tool.move", "workspace.viewport.tool.rotate",
                                  "workspace.viewport.tool.scale"};
            for (std::size_t i = 0; i < tools.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                if (DrawOverlayButton("##Tool", {toolX, toolY}, glyphs[i], state.tool == tools[i], true,
                                      localization.Get("editor", keys[i]).c_str(), fonts))
                    action.tool = tools[i];
                ImGui::PopID();
                toolX += ButtonWidth + ToolGap;
            }
            if (DrawOverlayButton("##Focus", {toolX, toolY}, OverlayGlyph::Focus, false, state.canFocusSelection,
                                  localization.Get("editor", "workspace.viewport.focus").c_str(), fonts))
                action.focusSelection = true;
        }
    }  // namespace

    /** @copydoc ResolveViewportToolbar */
    ViewportToolbarLayout ResolveViewportToolbar(const ImVec2 origin, const ImVec2 size) {
        const auto &tokens = Theme::GetActiveTokens();
        const float rowHeight = ControlHeight * tokens.sizes.uiScale;
        const float gap = tokens.spacing.propertyRowGap;
        const float gridX = origin.x + SideInset + 140.0F + ControlGap + 116.0F + ControlGap;
        ImVec2 tools{gridX + ButtonWidth + ToolGap, origin.y + TopInset};
        if (tools.x + ButtonWidth * 5.0F + ToolGap * 4.0F > origin.x + size.x - SideInset)
            tools = {origin.x + SideInset, tools.y + rowHeight + gap};
        const ImVec2 options{origin.x + SideInset, tools.y + rowHeight + gap};
        return {.toolsPosition = tools, .optionsPosition = options, .bottom = tools.y + rowHeight};
    }

    /** @copydoc ResolveViewportStatusRow */
    ViewportStatusRowLayout ResolveViewportStatusRow(const ImVec2 origin, const ImVec2 size, const std::size_t objectCount,
                                                     const ILocalizationService &localization) {
        const auto &tokens = Theme::GetActiveTokens();
        const auto &metrics = DesignSystem::MetricsFor(tokens, Ui::ComponentSize::Small);
        const float gap = tokens.spacing.propertyRowGap;
        const float inset = std::min(tokens.spacing.sidebarPaddingX, std::max(0.0F, size.x * 0.5F));
        const float available = std::max(0.0F, size.x - inset * 2.0F);
        const std::string objects =
            std::vformat(localization.Get("editor", "workspace.viewport.object_count"), std::make_format_args(objectCount));
        const float objectsWidth = std::min(available, ImGui::CalcTextSize(objects.c_str()).x + metrics.paddingX * 2.0F);
        const float height = std::max(metrics.minimumHeight, ImGui::GetTextLineHeight() + metrics.paddingY * 2.0F);
        const ImVec2 position{origin.x + inset, origin.y + std::max(0.0F, size.y - height - gap)};
        return {.objectsPosition = position,
                .objectsWidth = objectsWidth,
                .actionsPosition = {position.x + objectsWidth + gap, position.y},
                .actionsWidth = std::max(0.0F, available - objectsWidth - gap),
                .height = height};
    }

    /** @copydoc DrawViewportOverlay */
    ViewportOverlayAction DrawViewportOverlay(const ImVec2 origin, const ImVec2 size, const ViewportOverlayState &state,
                                              const Theme::Fonts &fonts, const ILocalizationService &localization) {
        ViewportOverlayAction action;
        if (size.x <= 0.0F || size.y <= 0.0F)
            return action;

        ImGui::PushID("ViewportOverlay");
        const ImVec2 controlPosition{origin.x + SideInset, origin.y + TopInset};
        const std::array projections{localization.Get("editor", "workspace.viewport.perspective").c_str(),
                                     localization.Get("editor", "workspace.viewport.orthographic").c_str()};
        int projection = state.camera.projection == Runtime::CameraProjection::Perspective ? 0 : 1;
        ImGui::SetCursorScreenPos(controlPosition);
        ImGui::PushItemWidth(140.0F);
        if (Ui::ComboControl("##Projection", &projection, projections.data(), static_cast<int>(projections.size()), fonts,
                             {.height = ControlHeight, .borderless = true}))
            action.projection = projection == 0 ? Runtime::CameraProjection::Perspective : Runtime::CameraProjection::Orthographic;
        ImGui::PopItemWidth();

        const char *shaded = localization.Get("editor", "workspace.viewport.shaded").c_str();
        int shading = 0;
        ImGui::SetCursorScreenPos({controlPosition.x + 140.0F + ControlGap, controlPosition.y});
        ImGui::PushItemWidth(116.0F);
        (void)Ui::ComboControl("##Shading", &shading, &shaded, 1, fonts, {.height = ControlHeight, .borderless = true});
        ImGui::PopItemWidth();

        if (const float gridX = controlPosition.x + 140.0F + ControlGap + 116.0F + ControlGap;
            DrawOverlayButton("##Grid", {gridX, controlPosition.y}, OverlayGlyph::Grid, state.gridVisible, true,
                              localization.Get("editor", "workspace.viewport.grid").c_str(), fonts))
            action.toggleGrid = true;

        DrawViewportTools(origin, size, state, fonts, localization, action);

        if (size.x >= 740.0F)
            action.axisView = DrawCompass(*ImGui::GetWindowDrawList(), {origin.x + size.x - 48.0F, origin.y + 64.0F}, state.camera);
        DrawStats(origin, size, state, localization);
        if (state.canReviewWithAgent) {
            const auto row = ResolveViewportStatusRow(origin, size, state.objectCount, localization);
            const auto &visible = localization.Get("editor", "workspace.viewport.review_with_agent");
            const auto label = visible + "###ReviewViewportWithAgent";
            const auto &tokens = Theme::GetActiveTokens();
            const auto &metrics = DesignSystem::MetricsFor(tokens, Ui::ComponentSize::Small);
            const float width = ImGui::CalcTextSize(visible.c_str()).x + 2 * metrics.paddingX;
            if (row.actionsWidth >= width) {
                ImGui::SetCursorScreenPos(row.actionsPosition);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0F);
                action.reviewWithAgent = Ui::Button({.label = label.c_str(),
                                                     .size = {width / tokens.sizes.uiScale, row.height / tokens.sizes.uiScale},
                                                     .componentSize = Ui::ComponentSize::Small});
                ImGui::PopStyleVar();
            }
        }
        ImGui::PopID();
        return action;
    }

    /** @copydoc DrawViewportPlaceholder */
    void DrawViewportPlaceholder(ImDrawList &drawList, const ImVec2 origin, const ImVec2 size) {
        const float width = size.x;
        const float height = size.y;
        const float centerX = origin.x + width * 0.5F;
        const float horizon = origin.y + height * 0.38F;
        const float ground = origin.y + height;

        drawList.AddRectFilledMultiColor(origin, ImVec2(origin.x + width, origin.y + height),
                                         ImGui::GetColorU32(ImVec4(0.05F, 0.06F, 0.09F, 1.0F)),
                                         ImGui::GetColorU32(ImVec4(0.05F, 0.06F, 0.09F, 1.0F)),
                                         ImGui::GetColorU32(ImVec4(0.09F, 0.11F, 0.15F, 1.0F)),
                                         ImGui::GetColorU32(ImVec4(0.09F, 0.11F, 0.15F, 1.0F)));

        const ImU32 gridColor = ImGui::GetColorU32(ImVec4(0.16F, 0.20F, 0.27F, 1.0F));
        constexpr int lineCount = 14;
        for (int line = 0; line <= lineCount; ++line) {
            const float ratio = static_cast<float>(line) / lineCount;
            const float xOffset = (ratio - 0.5F) * width;
            drawList.AddLine(ImVec2(centerX + xOffset, ground), ImVec2(centerX, horizon), gridColor, 0.7F);

            const float yPosition = ground - ratio * (ground - horizon);
            const float halfWidth = width * (1.0F - ratio * 0.90F) * 0.5F;
            drawList.AddLine(ImVec2(centerX - halfWidth, yPosition), ImVec2(centerX + halfWidth, yPosition), gridColor, 0.7F);
        }
        drawList.AddRectFilledMultiColor(ImVec2(origin.x, horizon - 12.0F), ImVec2(origin.x + width, horizon + 22.0F),
                                         ImGui::GetColorU32(ImVec4(0.01F, 0.22F, 0.44F, 0.0F)),
                                         ImGui::GetColorU32(ImVec4(0.01F, 0.22F, 0.44F, 0.0F)),
                                         ImGui::GetColorU32(ImVec4(0.03F, 0.38F, 0.60F, 0.35F)),
                                         ImGui::GetColorU32(ImVec4(0.03F, 0.38F, 0.60F, 0.35F)));
    }

    /** @copydoc DrawViewportMissingRendererMessage */
    void DrawViewportMissingRendererMessage(const ImVec2 origin, const ImVec2 size, const ILocalizationService &localization) {
        if (size.x <= 0.0F || size.y <= 0.0F)
            return;
        const std::string &message = localization.GetScoped("editor", "workspace.viewport", "renderer_missing");
        const float messageWidth = ImGui::CalcTextSize(message.c_str()).x;
        ImGui::SetCursorScreenPos(ImVec2(origin.x + size.x * 0.5F - messageWidth * 0.5F, origin.y + size.y * 0.52F));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.28F, 0.32F, 0.40F, 1.0F));
        ImGui::TextUnformatted(message.c_str());
        ImGui::PopStyleColor();
    }
}  // namespace Horo::Editor
