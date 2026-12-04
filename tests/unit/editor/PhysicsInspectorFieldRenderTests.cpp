#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Foundation/DataBus.h"
#include "editor/screens/workspace/panels/inspector/physics/editing/PhysicsInspectorFrame.h"
#include "editor/screens/workspace/panels/inspector/physics/editing/PhysicsInspectorWidgets.h"
#include "helpers/editor_ui/HeadlessImGuiFixture.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <imgui_internal.h>
#include <unordered_map>

using namespace Horo;
using namespace Horo::Editor;

namespace {
    /** @brief Stable localized strings intentionally exercise long narrow-width labels. */
    class Localization final : public ILocalizationService {
    public:
        const std::string &Get(std::string_view, const std::string_view key) const override {
            return messages_.try_emplace(std::string(key), "Uzun yerelleştirilmiş fizik denetimi açıklaması " + std::string(key))
                .first->second;
        }

    private:
        mutable std::unordered_map<std::string, std::string> messages_;
    };
}  // namespace

TEST_CASE("Physics fields stack wrapped labels over padded full-width controls", "[editor][physics][inspector][layout]") {
    using namespace PhysicsInspectorWidgets;
    Tests::HeadlessEditorGuiFixture frame{{640.0F, 900.0F}};
    EngineDataBus engine;
    EditorDataBus events;
    Localization localization;
    ImFont *font = ImGui::GetIO().Fonts->Fonts.front();
    const ThemeContext theme{.fonts = {.sans = font, .sansCompact = font, .sansEmphasis = font}};
    const EditorSettingsSnapshot settings{};
    const EditorGuiContext context{.engineEvents = engine,
                                   .editorEvents = events,
                                   .localization = localization,
                                   .theme = theme,
                                   .settings = settings};
    const float width = GENERATE(180.0F, 360.0F, 560.0F);
    float scalar = 1.25F;
    Math::Vec3 vector{1, 2, 3};
    int selected = 0;
    const std::array<const char *, 2> entries{"Static", "Dynamic"};
    auto identity = PhysicsInspectorText::Decimal(42);
    std::uint64_t value = 42;
    for (int index = 0; index < 3; ++index) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({width, 850});
        ImGui::Begin("PhysicsFieldLayout", nullptr, ImGuiWindowFlags_NoSavedSettings);
        const auto origin = ImGui::GetCursorScreenPos();
        const float outerWidth = ImGui::GetContentRegionAvail().x;
        REQUIRE(BeginFields());
        const auto start = ImGui::GetCursorScreenPos();
        const float fieldWidth = ImGui::GetContentRegionAvail().x;
        CHECK(start.x >= origin.x + Ui::ScaledLayoutValue(12) - 1);
        CHECK(start.x + fieldWidth == Catch::Approx(origin.x + outerWidth - Ui::ScaledLayoutValue(12)).margin(1));
        CHECK_FALSE(Scalar(context, "workspace.physics.linear_damping", scalar));
        CHECK(ImGui::GetItemRectMin().x == Catch::Approx(start.x));
        CHECK(ImGui::GetItemRectMax().x == Catch::Approx(start.x + fieldWidth).margin(1));
        CHECK(ImGui::GetItemRectMin().y > start.y + ImGui::GetFontSize());
        const float scalarBottom = ImGui::GetItemRectMax().y;
        CHECK_FALSE(Vector(context, "workspace.physics.linear_velocity", vector));
        CHECK(ImGui::GetItemRectMin().y > scalarBottom + ImGui::GetFontSize());
        CHECK(ImGui::GetItemRectMax().x == Catch::Approx(start.x + fieldWidth).margin(3));
        CHECK_FALSE(Choice(context, "workspace.physics.motion", "motion", selected, entries));
        CHECK(ImGui::GetItemRectMin().x == Catch::Approx(start.x));
        CHECK(ImGui::GetItemRectMax().x == Catch::Approx(start.x + fieldWidth).margin(1));
        CHECK_FALSE(Integer(context, "workspace.physics.body_object", identity, value));
        CHECK(ImGui::GetItemRectMin().x == Catch::Approx(start.x));
        CHECK(ImGui::GetItemRectMax().x == Catch::Approx(start.x + fieldWidth).margin(1));
        Stable(context, "workspace.physics.component_id", 42);
        CHECK((ImGui::GetCurrentContext()->LastItemData.ItemFlags & ImGuiItemFlags_Disabled) != 0);
        CHECK(ImGui::GetItemRectMax().x <= start.x + fieldWidth + 1);
        EndFields();
        CHECK(ImGui::GetCursorScreenPos().y > ImGui::GetItemRectMax().y);
        ImGui::End();
        ImGui::Render();
    }
    CHECK(scalar == 1.25F);
    CHECK(vector == Math::Vec3{1, 2, 3});
    CHECK(value == 42);
}

TEST_CASE("Physics frame allows Escape to discard a draft while the host action slot is occupied", "[editor][physics][inspector]") {
    Tests::HeadlessEditorGuiFixture frame;
    EngineDataBus engine;
    EditorDataBus events;
    Localization localization;
    const ThemeContext theme{frame.Fonts()};
    const EditorSettingsSnapshot settings{};
    const EditorGuiContext context{engine, events, localization, theme, settings};
    PhysicsInspectorDraft draft;
    const auto draw = [&] {
        frame.BeginFrame();
        ImGui::SetNextWindowFocus();
        ImGui::Begin("Physics action routing", nullptr, ImGuiWindowFlags_NoSavedSettings);
        const auto action = DrawPhysicsInspectorFrame(draft, {}, false, context);
        ImGui::End();
        frame.EndFrame();
        return action;
    };

    CHECK(draw() == PhysicsInspectorFrameAction::None);
    draft.dirty = true;
    CHECK(draw() == PhysicsInspectorFrameAction::None);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    CHECK(draw() == PhysicsInspectorFrameAction::Cancel);
    CHECK(draft.dirty);
}
