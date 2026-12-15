#include "Horo/Foundation/ErrorCode.h"
#include "ViewportRenderTestSupport.h"
#include "editor/screens/workspace/terrain/viewport/TerrainViewportCookControls.h"
#include "editor_ui/HeadlessImGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <string_view>
#include <vector>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    class CookLocalization final : public ILocalizationService {
    public:
        const std::string &Get(const std::string_view nameSpace, const std::string_view key) const override {
            requested.push_back(key);
            return text_.Get(nameSpace, key);
        }

        mutable std::vector<std::string_view> requested;

    private:
        Horo::Tests::ViewportRenderLocalization text_;
    };

    void BeginCookWindow() {
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({640, 380});
        ImGui::Begin("Terrain cook controls", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
    }

    [[nodiscard]] ImVec2 ItemCenter() {
        const auto min = ImGui::GetItemRectMin();
        const auto max = ImGui::GetItemRectMax();
        return {(min.x + max.x) * 0.5F, (min.y + max.y) * 0.5F};
    }
}  // namespace

TEST_CASE("Terrain cook status distinguishes current stale and failed receipts", "[unit][editor][terrain][viewport]") {
    const Horo::Editor::Tests::HeadlessEditorGuiFixture gui;
    CookLocalization localization;
    const auto render = [&](const bool running, const bool current, const std::optional<TerrainViewportCookOutcome> &outcome) {
        localization.requested.clear();
        gui.BeginFrame();
        BeginCookWindow();
        const auto *draw = ImGui::GetWindowDrawList();
        const int before = draw->VtxBuffer.Size;
        DrawTerrainViewportCookStatus(running, current, outcome, localization, gui.Fonts());
        const int vertices = draw->VtxBuffer.Size - before;
        ImGui::End();
        gui.EndFrame();
        return vertices;
    };

    const int idleVertices = render(false, false, std::nullopt);
    CHECK((localization.requested == std::vector<std::string_view>{"terrain.tools.cook_hint"}));

    const TerrainViewportCookOutcome success{};
    static_cast<void>(render(true, true, success));
    CHECK((localization.requested == std::vector<std::string_view>{"terrain.tools.cooking"}));
    static_cast<void>(render(false, true, success));
    CHECK((localization.requested == std::vector<std::string_view>{"terrain.tools.cooked"}));
    static_cast<void>(render(false, false, success));
    CHECK((localization.requested == std::vector<std::string_view>{"terrain.tools.cook_hint", "terrain.tools.cook_stale"}));

    const Error error{.code = ErrorCode{"terrain.cook.test_failure"}, .message = "The retained cook failed."};
    CHECK(render(false, false, TerrainViewportCookOutcome{&error}) > idleVertices);
    CHECK((localization.requested == std::vector<std::string_view>{"terrain.tools.cook_hint"}));
}

TEST_CASE("Terrain cook buttons emit only enabled actions", "[unit][editor][terrain][viewport]") {
    const Horo::Editor::Tests::HeadlessEditorGuiFixture gui;
    Horo::Tests::ViewportRenderLocalization localization;

    struct Buttons final {
        bool cook{};
        ImVec2 cookCenter;
        bool cancel{};
        ImVec2 cancelCenter;
    };

    const auto render = [&](const bool canCook, const bool canCancel) {
        gui.BeginFrame();
        BeginCookWindow();
        const bool cook = DrawTerrainViewportCookButton(canCook, localization);
        const auto cookCenter = ItemCenter();
        const bool cancel = DrawTerrainViewportCancelCookButton(canCancel, localization);
        const auto cancelCenter = ItemCenter();
        ImGui::End();
        gui.EndFrame();
        return Buttons{cook, cookCenter, cancel, cancelCenter};
    };
    const auto click = [&](const ImVec2 center, const bool canCook, const bool canCancel) {
        auto &io = ImGui::GetIO();
        io.AddMousePosEvent(center.x, center.y);
        static_cast<void>(render(canCook, canCancel));
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        static_cast<void>(render(canCook, canCancel));
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        return render(canCook, canCancel);
    };

    const auto initial = render(true, false);
    CHECK(click(initial.cookCenter, true, false).cook);
    CHECK_FALSE(click(initial.cancelCenter, true, false).cancel);
    CHECK_FALSE(click(initial.cookCenter, false, true).cook);
    CHECK(click(initial.cancelCenter, false, true).cancel);
}
