#include "ViewportPanelRenderSupport.h"
#include "ViewportRenderTestSupport.h"
#include "editor/screens/workspace/panels/viewport/ViewportOverlay.h"
#include "editor/screens/workspace/panels/viewport/ViewportSceneReview.h"
#include "editor/screens/workspace/panels/viewport/ViewportSurfacePresentation.h"
#include "editor_ui/HeadlessImGuiFixture.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Editor {
    class IEditorViewportRenderer;
}

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<Horo::Editor::IEditorViewportRenderer>);

    /** @brief Keeps logical coordinates and item identity stable between offscreen frames. */
    void BeginViewportHost() {
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({860, 560});
        ImGui::Begin("Scene viewport surface", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
    }
}  // namespace

TEST_CASE("Scene viewport requests its visible framebuffer extent", "[unit][editor][viewport]") {
    using Horo::Editor::ResolveViewportSurfaceExtent;

    const auto scaled = ResolveViewportSurfaceExtent({400, 280}, {2, 1.5F});
    CHECK(scaled.width == 800);
    CHECK(scaled.height == 420);
    const auto fractional = ResolveViewportSurfaceExtent({0.25F, 54.9F}, {1, 1});
    CHECK(fractional.width == 1);
    CHECK(fractional.height == 54);
    const auto hidden = ResolveViewportSurfaceExtent({400, 0}, {2, 2});
    CHECK(hidden.width == 0);
    CHECK(hidden.height == 0);
    const auto unavailable = ResolveViewportSurfaceExtent({400, 280}, {0, 2});
    CHECK(unavailable.width == 0);
    CHECK(unavailable.height == 0);
    const auto overflow = ResolveViewportSurfaceExtent({400, 280}, {std::numeric_limits<float>::max(), 2});
    CHECK(overflow.width == 0);
    CHECK(overflow.height == 0);
}

TEST_CASE("Scene viewport submits presentation requests through its bound surface", "[unit][editor][viewport]") {
    using namespace Horo::Editor;
    const Tests::HeadlessEditorGuiFixture gui{{900, 600}};
    Tests::ViewportRenderSupport::FakeViewportSurface surface;
    constexpr ImVec2 size{400, 280};
    constexpr ImVec2 scale{2, 1.5F};
    const Horo::Render::RenderLight light{.stableIdentity = 42};

    const auto drawFrame = [&](IEditorViewportSurface *binding, const bool grid, const Horo::Render::RenderLight *selection) {
        gui.BeginFrame();
        BeginViewportHost();
        const ViewportSurfaceLayout layout{ImGui::GetCursorScreenPos(), size.x, size.y};
        const auto drawn = DrawBoundViewportSurface(*ImGui::GetWindowDrawList(), layout, scale, binding, grid, selection);
        ImGui::End();
        gui.EndFrame();
        return drawn;
    };

    CHECK(drawFrame(&surface, false, &light));
    CHECK((surface.requestedExtent == EditorViewportExtent{800, 420}));
    CHECK_FALSE(surface.gridOptions.visible);
    REQUIRE(surface.lightVisualizerOptions.selectedLight);
    CHECK(surface.lightVisualizerOptions.selectedLight->stableIdentity == light.stableIdentity);

    surface.ready = false;
    CHECK_FALSE(drawFrame(&surface, true, nullptr));
    CHECK(surface.gridOptions.visible);
    CHECK_FALSE(surface.lightVisualizerOptions.selectedLight);
    CHECK_FALSE(drawFrame(nullptr, false, nullptr));
    CHECK(surface.gridOptions.visible);
}

TEST_CASE("Scene review reserves space before the viewport draws its borrowed image", "[unit][editor][viewport]") {
    using namespace Horo::Editor;

    const Tests::HeadlessEditorGuiFixture gui{{900, 600}};
    const Horo::Tests::ViewportRenderLocalization localization;
    const AgentSceneReviewView review{.id = 45, .objectCount = 1};
    ViewportSceneReviewScrollState scrollState;
    constexpr ImVec2 size{400, 280};
    constexpr ViewportSurfaceImage texture{.textureId = 0x11223, .u0 = 0.25F, .v0 = 0.75F, .u1 = 0.75F, .v1 = 0.25F};
    const auto drawFrame = [&](const AgentSceneReviewView *visibleReview, const ViewportSurfaceImage &image, const bool ready) {
        gui.BeginFrame();
        BeginViewportHost();
        const auto *parentDrawList = ImGui::GetWindowDrawList();
        const auto parentPadding = ImGui::GetStyle().WindowPadding;
        ViewportSurfaceFrame frame;
        {
            const ViewportSurfaceScope surface{size};
            frame = surface.BeginContent(visibleReview, scrollState, gui.Fonts(), localization);
            CHECK_FALSE(frame.reviewDecision);
            auto &draw = *ImGui::GetWindowDrawList();
            const int initial = draw.VtxBuffer.Size;
            const bool admitted = DrawViewportSurface(draw, frame.layout, image, ready);
            CHECK(admitted == (ready && image.textureId != 0));
            CHECK(draw.VtxBuffer.Size > initial);
            if (admitted) {
                REQUIRE(draw.VtxBuffer.Size == initial + 4);
                CHECK(draw.VtxBuffer[initial].uv.x == image.u0);
                CHECK(draw.VtxBuffer[initial].uv.y == image.v0);
                CHECK(draw.VtxBuffer[initial + 2].uv.x == image.u1);
                CHECK(draw.VtxBuffer[initial + 2].uv.y == image.v1);
                CHECK(std::ranges::any_of(draw.CmdBuffer, [&](const ImDrawCmd &command) {
                    return command.ElemCount != 0 && command.GetTexID() == image.textureId;
                }));
            }
        }
        CHECK(ImGui::GetWindowDrawList() == parentDrawList);
        CHECK(ImGui::GetStyle().WindowPadding.x == parentPadding.x);
        CHECK(ImGui::GetStyle().WindowPadding.y == parentPadding.y);
        ImGui::End();
        gui.EndFrame();
        return frame.layout;
    };

    const auto fullSurface = drawFrame(nullptr, texture, true);
    CHECK(fullSurface.width == size.x);
    CHECK(fullSurface.height == size.y);
    const auto reviewedSurface = drawFrame(&review, texture, true);
    CHECK(reviewedSurface.width == size.x);
    CHECK(reviewedSurface.height > 0);
    CHECK(reviewedSurface.height < size.y);
    CHECK(reviewedSurface.origin.y > fullSurface.origin.y);
    CHECK(reviewedSurface.origin.y + reviewedSurface.height == fullSurface.origin.y + fullSurface.height);
    static_cast<void>(drawFrame(nullptr, {}, true));
    static_cast<void>(drawFrame(nullptr, texture, false));
}

TEST_CASE("Scene viewport protects controls and preserves owned pointer capture", "[unit][editor][viewport]") {
    using namespace Horo::Editor;

    const Tests::HeadlessEditorGuiFixture gui{{900, 600}};
    const Horo::Tests::ViewportRenderLocalization localization;
    constexpr ImVec2 size{400, 280};
    ViewportSceneReviewScrollState scrollState;
    ImVec2 origin{};
    float toolbarBottom{};
    float footerTop{};
    const auto drawFrame = [&](const ImVec2 pointer, const ViewportSurfaceInputState &state) {
        ImGui::GetIO().AddMousePosEvent(pointer.x, pointer.y);
        gui.BeginFrame();
        BeginViewportHost();
        ViewportSurfaceInput result;
        {
            const ViewportSurfaceScope surface{size};
            const auto frame = surface.BeginContent(nullptr, scrollState, gui.Fonts(), localization);
            origin = frame.layout.origin;
            toolbarBottom = ResolveViewportToolbar(origin, size).bottom;
            footerTop = ResolveViewportStatusRow(origin, size, state.objectCount, localization).objectsPosition.y;
            result = PrepareViewportSurfaceInput(frame.layout, state, localization);
        }
        ImGui::End();
        gui.EndFrame();
        return result;
    };

    const ViewportSurfaceInputState allowed{.objectCount = 3, .inputEligible = true};
    static_cast<void>(drawFrame({0, 0}, allowed));
    const ImVec2 toolbar{origin.x + 120.0F, toolbarBottom - 2.0F};
    const ImVec2 footer{origin.x + 120.0F, footerTop + 1.0F};
    const ImVec2 canvas{origin.x + 120.0F, (toolbarBottom + footerTop) * 0.5F};
    CHECK_FALSE(drawFrame(toolbar, allowed).interactive);
    CHECK_FALSE(drawFrame(footer, allowed).interactive);
    const auto idle = drawFrame(canvas, allowed);
    CHECK(idle.interactive);
    CHECK(idle.hovered);
    auto blocked = allowed;
    blocked.navigationCapturesPointer = true;
    CHECK_FALSE(drawFrame(canvas, blocked).interactive);
    blocked.ownsCapture = true;
    CHECK(drawFrame(toolbar, blocked).interactive);
    blocked.inputEligible = false;
    const auto modal = drawFrame(canvas, blocked);
    CHECK(modal.interactive);
    CHECK_FALSE(modal.hovered);
}
