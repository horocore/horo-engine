#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/panels/inspector/contributions/InspectorContributionPresentation.h"
#include "editor_ui/HeadlessImGuiFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstdint>
#include <limits>
#include <string_view>
#include <unordered_map>

namespace {
    using namespace Horo::Editor;
    using namespace Horo::Extensions;

    /** @brief Keeps a stable copy of every key requested by the real controls. */
    class Localization final : public ILocalizationService {
    public:
        const std::string &Get(std::string_view, std::string_view key) const override {
            return messages_.try_emplace(std::string(key), key).first->second;
        }

    private:
        mutable std::unordered_map<std::string, std::string> messages_;
    };

    /** @brief Draws the real contribution target without loading a workspace, scene owner or extension host. */
    struct Presenter final {
        struct Geometry final {
            ImVec2 control;
            ImVec2 background;
        };

        Tests::HeadlessEditorGuiFixture gui{{640, 480}};
        EditorThemeFrame theme;
        Localization localization;
        std::string provider{"fixture.package"};
        std::string surface{"fixture.inspector"};
        std::string behavior{"game.fixture.counter"};
        std::array<std::string, 1> fields{"count"};
        InspectorContributionFrame frame{
            .theme = theme,
            .fonts = gui.Fonts(),
            .localization = localization,
            .text = [](const EditorUiText &text) { return text.value.c_str(); },
            .provider = provider,
            .surface = surface,
            .behavior = behavior,
            .coveredFields = fields,
            .approved = true,
            .enabled = true,
            .inputAdmitted = true,
            .commandAvailable = true,
        };

        Presenter() {
            ImGui::GetIO().IniFilename = nullptr;
            Theme::ApplyCurrentTheme();
        }

        Geometry Draw(InspectorContributionDraft &draft, const InspectorContributionIntentSink &emit, float width = 300) const {
            gui.BeginFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({width, 440});
            ImGui::Begin("Inspector contribution", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize);
            DrawInspectorContribution(draft, frame, emit);
            const auto min = ImGui::GetItemRectMin();
            const auto max = ImGui::GetItemRectMax();
            const Geometry geometry{{(min.x + max.x) * 0.5F, (min.y + max.y) * 0.5F}, {width - 10.0F, 420.0F}};
            ImGui::End();
            gui.EndFrame();
            return geometry;
        }

        void Click(ImVec2 point, InspectorContributionDraft &draft, const InspectorContributionIntentSink &emit) const {
            auto &io = ImGui::GetIO();
            io.AddMousePosEvent(point.x, point.y);
            io.AddMouseButtonEvent(0, true);
            Draw(draft, emit);
            io.AddMouseButtonEvent(0, false);
            Draw(draft, emit);
        }
    };

    /** @brief Provides the same bound, typed projection consumed by the mounted Inspector. */
    InspectorContributionDraft NumberDraft(EditorUiNumberNode number) {
        InspectorContributionDraft draft;
        draft.form = {.id = {"fixture.inspector"},
                      .title = {EditorUiTextKind::LocalizationKey, "fixture.title"},
                      .nodes = {{std::move(number)}}};
        draft.fields.front() = {.bound = true, .editable = true};
        return draft;
    }

    /** @brief Enters replacement text into the active primitive without manufacturing a commit. */
    void TypeReplacement(const Presenter &ui, InspectorContributionDraft &draft, const InspectorContributionIntentSink &emit,
                         const char *value) {
        auto &io = ImGui::GetIO();
        const auto modifier = io.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
        io.AddKeyEvent(modifier, true);
        io.AddKeyEvent(ImGuiKey_A, true);
        ui.Draw(draft, emit);
        io.AddKeyEvent(ImGuiKey_A, false);
        io.AddKeyEvent(modifier, false);
        io.AddInputCharactersUTF8(value);
        ui.Draw(draft, emit);
    }
}  // namespace

TEST_CASE("Inspector contribution approval uses the native input and command gates", "[editor][inspector][contribution]") {
    Presenter ui;
    InspectorContributionDraft draft;
    ui.frame.approved = false;
    unsigned approvals{};
    const InspectorContributionIntentSink emit = [&](InspectorContributionIntent intent) {
        REQUIRE(std::holds_alternative<InspectorContributionApprovalIntent>(intent));
        ++approvals;
        return InspectorContributionResult::Accepted;
    };
    ui.Draw(draft, emit, 210);
    const auto button = ui.Draw(draft, emit).control;

    ui.frame.commandAvailable = false;
    ui.Click(button, draft, emit);
    CHECK(approvals == 0);
    ui.frame.commandAvailable = true;
    ui.frame.inputAdmitted = false;
    ui.Click(button, draft, emit);
    CHECK(approvals == 0);
    ui.frame.inputAdmitted = true;
    ui.Click(button, draft, emit);
    CHECK(approvals == 1);
    CHECK_FALSE(draft.render);
}

TEST_CASE("Inspector contribution proposals preserve exact integer text and report rejected input", "[editor][inspector][contribution]") {
    struct Input final {
        const char *text;
        std::optional<std::int64_t> expected;
        InspectorContributionResult result{InspectorContributionResult::Accepted};
    };
    using enum InspectorContributionResult;
    const auto input = GENERATE(Input{"-9223372036854775808", std::numeric_limits<std::int64_t>::min()},
                                Input{"9223372036854775808", {}}, Input{"000000000000000000001", {}},
                                Input{"99", std::int64_t{99}, InvalidValue});
    CAPTURE(input.text);
    Presenter ui;
    auto draft = NumberDraft({.base = {.id = {"fixture.count"}, .label = {EditorUiTextKind::LocalizationKey, "fixture.label"}},
                              .binding = {"count"},
                              .numberKind = EditorUiNumberKind::Integer,
                              .value = std::int64_t{9007199254740993}});
    draft.buffers.front() = "9007199254740993";
    std::optional<std::int64_t> candidate;
    const InspectorContributionIntentSink emit = [&](InspectorContributionIntent intent) {
        const auto &edit = std::get<InspectorContributionEditIntent>(intent);
        CHECK(edit.node.value == "fixture.count");
        candidate = std::get<std::int64_t>(edit.value);
        return input.result;
    };
    ui.Draw(draft, emit, 210);
    const auto geometry = ui.Draw(draft, emit);
    REQUIRE(draft.render);
    ui.Click(geometry.control, draft, emit);
    TypeReplacement(ui, draft, emit, input.text);
    CHECK_FALSE(candidate);
    ui.Click(geometry.background, draft, emit);
    CHECK(candidate == input.expected);
    CHECK(draft.invalidValue == (!input.expected || input.result == InvalidValue));
    CHECK(std::get<std::int64_t>(std::get<EditorUiNumberNode>(draft.form.nodes.front().payload).value) == 9007199254740993);
}

TEST_CASE("Inspector contribution drops scalar preview and geometry when theme admission is lost",
          "[editor][inspector][contribution]") {
    Presenter ui;
    auto draft = NumberDraft({.base = {.id = {"fixture.count"},
                                      .label = {EditorUiTextKind::LocalizationKey, "fixture.label"},
                                      .accessibleLabel = {EditorUiTextKind::LocalizationKey, "fixture.accessible"},
                                      .custom = EditorUiCustomPresentation{.widget = EditorUiCustomWidget::ScalarDial,
                                                                           .font = EditorThemeFontRole::SansEmphasis,
                                                                           .icon = EditorThemeIconRole::Info}},
                              .binding = {"count"},
                              .value = 25.0,
                              .minimum = 0.0,
                              .maximum = 100.0});
    draft.scalars.emplace_back(0, EditorUiScalarState{});
    const InspectorContributionIntentSink emit = [](InspectorContributionIntent) {
        FAIL("A preview gesture cannot emit a contribution intent");
        return InspectorContributionResult::Ignored;
    };
    ui.Draw(draft, emit, 210.0F);
    const auto dial = ui.Draw(draft, emit).control;
    REQUIRE(draft.render);
    auto &io = ImGui::GetIO();
    io.AddMousePosEvent(dial.x, dial.y);
    io.AddMouseButtonEvent(0, true);
    ui.Draw(draft, emit);
    CHECK(draft.render->accessibility.front().preview);

    const auto revision = ui.theme.revision;
    ui.theme.revision = 0;
    ui.Draw(draft, emit);
    CHECK_FALSE(draft.render);
    CHECK_FALSE(draft.scalars.front().second.editing);
    CHECK(draft.scalars.front().second.preview == 25.0);
    io.AddMouseButtonEvent(0, false);
    ui.theme.revision = revision;
    ui.Draw(draft, emit);
    REQUIRE(draft.render);
    CHECK_FALSE(draft.render->accessibility.front().preview);
}
