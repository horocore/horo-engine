#include "ViewportRenderTestSupport.h"
#include "editor/screens/workspace/assets/AssetSceneDrop.h"
#include "editor/screens/workspace/panels/viewport/ViewportAssetDropInteraction.h"
#include "editor/screens/workspace/panels/viewport/ViewportSurfacePresentation.h"
#include "editor_ui/HeadlessImGuiFixture.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("Viewport asset drag submits the exact Scene placement or cancels once", "[unit][editor][viewport]") {
    using namespace Horo::Editor;

    const Tests::HeadlessEditorGuiFixture gui{{500, 300}};
    const Horo::Tests::ViewportRenderLocalization localization;
    auto &io = ImGui::GetIO();
    ViewportAssetDropInteraction interaction;
    constexpr auto assetId = "50000000-0000-4000-8000-000000000001";
    auto payload = MakeAssetSceneDragPayload(assetId, "core.mesh", "project/mesh.obj", true);
    const auto parsed = Horo::Assets::AssetId::Parse("50000000-0000-4000-8000-000000000002");
    REQUIRE(parsed.HasValue());
    payload.fence = {.session = parsed.Value(), .revision = {81}, .replacementEpoch = 5};
    constexpr auto depthRange = Horo::Math::ClipDepthRange::ZeroToOne;
    constexpr DocumentRevision documentRevision{83};
    constexpr ImVec2 size{70, 56};
    const auto drawFrame = [&](const bool sendPayload) {
        gui.BeginFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({500, 300});
        ImGui::Begin("Viewport asset drop", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        if (sendPayload && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceExtern | ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
            ImGui::SetDragDropPayload(AssetSceneDragPayloadType, &payload, sizeof(payload));
            ImGui::EndDragDropSource();
        }
        ImGui::SetCursorScreenPos({16, 16});
        ImGui::InvisibleButton("##ViewportSurface", size);
        auto result = interaction.Accept(*ImGui::GetWindowDrawList(), {.origin = {16, 16}, .width = size.x, .height = size.y},
                                         documentRevision, depthRange, localization);
        ImGui::End();
        gui.EndFrame();
        return result;
    };
    io.AddMousePosEvent(51, 30);
    static_cast<void>(drawFrame(false));
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    const auto held = drawFrame(true);
    REQUIRE(held.active);
    const auto *preview = std::get_if<ViewportAssetPlacement>(&held.intent);
    REQUIRE(preview);
    CHECK(preview->action == ViewportAssetPlacement::Action::Preview);
    CHECK(preview->request.target == AssetSceneDropTarget::Viewport);
    CHECK_FALSE(preview->request.parent);
    CHECK(preview->request.assetId == assetId);
    CHECK(preview->request.assetType == "core.mesh");
    CHECK(preview->request.absoluteAssetPath == "project/mesh.obj");
    CHECK(preview->request.normalizedX == Catch::Approx(0.5F));
    CHECK(preview->request.normalizedY == Catch::Approx(0.25F));
    CHECK(preview->request.aspect == Catch::Approx(1.25F));
    CHECK(preview->request.depthRange == depthRange);
    CHECK(preview->request.documentRevision == documentRevision);
    CHECK(preview->request.fence == payload.fence);

    SECTION("One release delivers the retained reference") {
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        const auto released = drawFrame(false);
        REQUIRE(released.active);
        const auto *delivery = std::get_if<ViewportAssetPlacement>(&released.intent);
        REQUIRE(delivery);
        CHECK(delivery->action == ViewportAssetPlacement::Action::Deliver);
        CHECK(delivery->request.fence == payload.fence);
        const auto idle = drawFrame(false);
        CHECK_FALSE(idle.active);
        CHECK(std::holds_alternative<std::monostate>(idle.intent));
    }

    SECTION("Escape withdraws the preview and suppresses delivery of the same drag") {
        io.AddKeyEvent(ImGuiKey_Escape, true);
        const auto cancelled = drawFrame(true);
        CHECK(cancelled.active);
        CHECK(std::holds_alternative<ViewportCancelAssetPlacement>(cancelled.intent));
        io.AddKeyEvent(ImGuiKey_Escape, false);
        const auto retained = drawFrame(true);
        CHECK(retained.active);
        CHECK(std::holds_alternative<std::monostate>(retained.intent));
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        const auto released = drawFrame(false);
        CHECK(released.active);
        CHECK(std::holds_alternative<std::monostate>(released.intent));
        static_cast<void>(drawFrame(false));
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        const auto next = drawFrame(true);
        CHECK(next.active);
        CHECK(std::holds_alternative<ViewportAssetPlacement>(next.intent));
    }

    SECTION("Leaving the viewport withdraws the preview once") {
        io.AddMousePosEvent(250, 140);
        const auto left = drawFrame(true);
        CHECK_FALSE(left.active);
        CHECK(std::holds_alternative<ViewportCancelAssetPlacement>(left.intent));
        CHECK(std::holds_alternative<std::monostate>(drawFrame(true).intent));
    }
}
