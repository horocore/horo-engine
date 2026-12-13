#include "Horo/Runtime/Ui/UiErrors.h"
#include "Horo/Runtime/Ui/UiRenderGeometry.h"
#include "Horo/Runtime/Ui/UiRenderSnapshot.h"
#include "Horo/Runtime/Ui/UiStyle.h"
#include "Horo/Runtime/Ui/UiVisualAccessibility.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Runtime::Ui {
    namespace {
        ConfigurationSchema VisualUiSchema(const bool validate = true) {
            ConfigurationSchema schema;
            for (auto descriptor : MakeUiVisualAccessibilityContribution().settings) {
                if (!validate)
                    descriptor.validation = {};
                REQUIRE(schema.Register(descriptor).HasValue());
            }
            REQUIRE(schema.Seal().HasValue());
            return schema;
        }
    }  // namespace

    TEST_CASE("UI visual preferences capture scale and contrast atomically and preserve readable typography",
              "[runtime_ui][accessibility][visual]") {
        const auto schema = VisualUiSchema();
        ConfigurationResolutionRequest inputs;
        const auto first = UiVisualAccessibilitySnapshot::Capture(ConfigurationResolver::Resolve(schema, inputs, 1).Value());
        REQUIRE(first.HasValue());
        REQUIRE(first.Value().TextSize(18).Value() == 18);
        inputs.user.emplace(SettingKey{"accessibility.visual.ui.ui_scale"}, ConfigurationInputValue{std::int64_t{500}, {}});
        inputs.user.emplace(SettingKey{"accessibility.visual.ui.high_contrast"}, ConfigurationInputValue{true, {}});
        const auto second = UiVisualAccessibilitySnapshot::Capture(ConfigurationResolver::Resolve(schema, inputs, 2).Value());
        REQUIRE(second.HasValue());
        REQUIRE(second.Value().UiScale() == 0.5F);
        CHECK(second.Value().ScaleFactor() == UiCanvasScaleFactor{1, 2});
        REQUIRE(second.Value().HighContrast());
        REQUIRE(second.Value().TextSize(18).Value() == 16);
        REQUIRE(second.Value().TextSize(40).Value() == 20);
        REQUIRE(first.Value().Revision() == 1);
        REQUIRE_FALSE(first.Value().HighContrast());
        REQUIRE(first.Value().TextSize(std::numeric_limits<float>::quiet_NaN()).HasError());
        REQUIRE(first.Value().TextSize(std::numeric_limits<float>::max()).HasError());
        inputs.user[SettingKey{"accessibility.visual.ui.ui_scale"}].value = std::int64_t{3001};
        REQUIRE(ConfigurationResolver::Resolve(schema, inputs, 3).HasError());
        const auto malformed = ConfigurationResolver::Resolve(VisualUiSchema(false), inputs, 3);
        REQUIRE(malformed.HasValue());
        REQUIRE(UiVisualAccessibilitySnapshot::Capture(malformed.Value()).HasError());
    }

    TEST_CASE("UI visual settings round-trip the exact user scale and contrast beneath session overrides",
              "[runtime_ui][accessibility][visual]") {
        const auto schema = VisualUiSchema();
        const SettingKey scale{"accessibility.visual.ui.ui_scale"};
        const SettingKey contrast{"accessibility.visual.ui.high_contrast"};
        ConfigurationResolutionRequest inputs;
        inputs.user[scale].value = std::int64_t{2999};
        inputs.user[contrast].value = true;
        inputs.session[scale].value = std::int64_t{500};
        inputs.session[contrast].value = false;
        const auto active = ConfigurationResolver::Resolve(schema, inputs, 1);
        REQUIRE(active.HasValue());
        const auto initial = UiVisualAccessibilitySnapshot::Capture(active.Value());
        REQUIRE(initial.HasValue());
        CHECK(initial.Value().ScaleFactor() == UiCanvasScaleFactor{1, 2});
        CHECK_FALSE(initial.Value().HighContrast());

        const auto saved = active.Value().SourceToJson(ConfigurationSource::User);
        const auto user = ConfigurationResolver::ParseDocument(schema, saved, "user");
        REQUIRE(user.HasValue());
        const auto next = ConfigurationResolver::Resolve(schema, {.user = user.Value()}, 2);
        REQUIRE(next.HasValue());
        const auto restored = UiVisualAccessibilitySnapshot::Capture(next.Value());
        REQUIRE(restored.HasValue());
        CHECK(restored.Value().ScaleFactor() == UiCanvasScaleFactor{2999, 1000});
        CHECK(restored.Value().HighContrast());
    }

    TEST_CASE("Invalid UI scale leaves the published contrast and scale unchanged", "[runtime_ui][accessibility][visual]") {
        ConfigurationService service{VisualUiSchema()};
        const auto initial = service.Snapshot();
        const SettingKey scale{"accessibility.visual.ui.ui_scale"};
        const SettingKey contrast{"accessibility.visual.ui.high_contrast"};
        ConfigurationDraft draft{.baseRevision = initial.Revision(),
                                 .proposedValues = {{scale, std::int64_t{3000}}, {contrast, true}},
                                 .source = ConfigurationSource::User};
        for (const std::int64_t invalid : {499, 3001}) {
            auto rejected = draft;
            rejected.proposedValues.at(scale) = invalid;
            REQUIRE(service.Commit(rejected).HasError());
            const auto retained = UiVisualAccessibilitySnapshot::Capture(service.Snapshot());
            REQUIRE(retained.HasValue());
            CHECK(retained.Value().Revision() == initial.Revision());
            CHECK(retained.Value().UiScale() == 1);
            CHECK_FALSE(retained.Value().HighContrast());
        }
        REQUIRE(service.Commit(draft).HasValue());
        const auto accepted = UiVisualAccessibilitySnapshot::Capture(service.Snapshot());
        REQUIRE(accepted.HasValue());
        CHECK(accepted.Value().UiScale() == 3);
        CHECK(accepted.Value().HighContrast());
    }

    TEST_CASE("Visual state indicators use distinct shapes and preserve exact presentation scopes", "[runtime_ui][accessibility][visual]") {
        const UiDrawCommand surface{.rect = {{-200, -300}, {6400, 2048}},
                                    .transform = 2,
                                    .clip = 3,
                                    .mask = 4,
                                    .opacity = 0.1F,
                                    .payload = UiSolidDraw{{1, 0, 0, 1}},
                                    .group = 5};
        std::array<UiDrawCommand, UiVisualIndicatorLimits::Commands> indicators;
        const auto states = (UiVisualState::Checked | UiVisualState::Selected) | UiVisualState::Focused | UiVisualState::Pressed |
                            UiVisualState::Disabled | UiVisualState::Invalid | UiVisualState::Busy;
        const auto result = ProjectUiVisualIndicators(states, surface, indicators);
        REQUIRE(result.HasValue());
        REQUIRE(result.Value() == indicators.size());
        const auto &outer = std::get<UiBorderDraw>(indicators[0].payload);
        const auto &inner = std::get<UiBorderDraw>(indicators[1].payload);
        CHECK(outer.color == UiLinearColor{0, 0, 0, 1});
        CHECK(inner.color == UiLinearColor{1, 1, 1, 1});
        CHECK(indicators[1].rect.origin.x == surface.rect.origin.x + outer.width);
        for (const auto &mark : indicators) {
            CHECK(mark.transform == surface.transform);
            CHECK(mark.clip == surface.clip);
            CHECK(mark.mask == surface.mask);
            CHECK(mark.group == surface.group);
            CHECK(mark.opacity == 1.0F);
            CHECK(mark.rect.origin.x >= surface.rect.origin.x);
            CHECK(mark.rect.origin.y >= surface.rect.origin.y);
            CHECK(mark.rect.origin.x + mark.rect.extent.width <= surface.rect.origin.x + surface.rect.extent.width);
            CHECK(mark.rect.origin.y + mark.rect.extent.height <= surface.rect.origin.y + surface.rect.extent.height);
        }
        std::array<UiDrawCommand, UiVisualIndicatorLimits::Commands> disabled, selected;
        REQUIRE(ProjectUiVisualIndicators(UiVisualStateMask{UiVisualState::Disabled}, surface, disabled).Value() == 2);
        REQUIRE(ProjectUiVisualIndicators(UiVisualStateMask{UiVisualState::Selected} | UiVisualState::HighContrast, surface, selected)
                    .Value() == 2);
        CHECK(disabled[0].rect == selected[0].rect);
        CHECK(disabled[1].rect.extent.width > selected[1].rect.extent.width);
        CHECK(std::get<UiSolidDraw>(disabled[1].payload).color == std::get<UiSolidDraw>(selected[1].payload).color);
    }

    TEST_CASE("Compact control badges preserve both focus borders in normal and high contrast styles",
              "[runtime_ui][accessibility][visual]") {
        auto states = (UiVisualState::Checked | UiVisualState::Selected) | UiVisualState::Focused | UiVisualState::Pressed |
                      UiVisualState::Disabled | UiVisualState::Invalid | UiVisualState::Busy;
        SECTION("Normal") {}
        SECTION("High contrast") {
            states = states | UiVisualState::HighContrast;
        }
        for (const UiLogicalExtent extent :
             {UiLogicalExtent{24 * 64, 24 * 64}, UiLogicalExtent{64 * 64, 8 * 64}, UiLogicalExtent{41 * 64, 24 * 64}}) {
            const UiDrawCommand surface{.rect = {{-256, 512}, extent}, .payload = UiSolidDraw{}};
            std::array<UiDrawCommand, UiVisualIndicatorLimits::Commands> output;
            const auto result = ProjectUiVisualIndicators(states, surface, output);
            REQUIRE(result.HasValue());
            REQUIRE(result.Value() == output.size());
            const auto &inner = output[1];
            const auto width = std::get<UiBorderDraw>(inner.payload).width;
            REQUIRE(width > 0);
            for (const auto &mark : std::span{output}.subspan(UiVisualIndicatorLimits::FocusCommands)) {
                CHECK(mark.rect.origin.x >= inner.rect.origin.x + width);
                CHECK(mark.rect.origin.y >= inner.rect.origin.y + width);
                CHECK(mark.rect.origin.x + mark.rect.extent.width <= inner.rect.origin.x + inner.rect.extent.width - width);
                CHECK(mark.rect.origin.y + mark.rect.extent.height <= inner.rect.origin.y + inner.rect.extent.height - width);
            }
        }
    }

    TEST_CASE("Compact selected and disabled controls keep every stroke after pixel snapping",
              "[runtime_ui][accessibility][visual][pixel_snap]") {
        const UiResolvedScreenCanvas canvas{{25600, 25600}, {400, 400}, {1, 1}, {0, 0, 400, 400}, {}, {}, {}, {}, UiPixelSnapMode::Edges};
        auto states = (UiVisualState::Focused | UiVisualState::Selected) | UiVisualState::Disabled;
        UiDrawCommand surface{.rect = {{0, 0}, {12 * 64, 24 * 64}}, .payload = UiSolidDraw{}};
        std::size_t expected = UiVisualIndicatorLimits::FocusCommands + 4;
        SECTION("Selected dot alongside disabled dash") {}
        SECTION("All high contrast indicators on a square target") {
            surface.rect.extent.width = 24 * 64;
            states = states | UiVisualState::HighContrast | UiVisualState::Checked | UiVisualState::Pressed | UiVisualState::Invalid |
                     UiVisualState::Busy;
            expected = UiVisualIndicatorLimits::Commands;
        }
        std::array<UiDrawCommand, UiVisualIndicatorLimits::Commands> output;
        const auto count = ProjectUiVisualIndicators(states, surface, output);
        REQUIRE(count.HasValue());
        REQUIRE(count.Value() == expected);
        for (const auto &mark : std::span{output}.first(count.Value()).subspan(UiVisualIndicatorLimits::FocusCommands)) {
            const auto [origin, extent] = mark.rect;
            const auto start = SnapUiPointToPixels(canvas, origin.x, origin.y);
            const auto end = SnapUiPointToPixels(canvas, origin.x + extent.width, origin.y + extent.height);
            REQUIRE(start.HasValue());
            REQUIRE(end.HasValue());
            CHECK(end.Value().x > start.Value().x);
            CHECK(end.Value().y > start.Value().y);
        }
    }

    TEST_CASE("Visual indicator preparation is bounded and rejects overflowing layout without touching scratch",
              "[runtime_ui][accessibility][visual]") {
        UiDrawCommand surface{.rect = {{0, 0}, {2048, 2048}}, .payload = UiSolidDraw{}};
        std::array<UiDrawCommand, UiVisualIndicatorLimits::Commands> output;
        const UiVisualStateMask state{UiVisualState::Focused};
        output.front().transform = 42;
        const auto noCapacity = ProjectUiVisualIndicators(state, surface, std::span{output}.first(1));
        REQUIRE(noCapacity.HasError());
        CHECK(noCapacity.ErrorValue().code.Value() == UiErrors::CapacityExceeded.code.Value());
        surface.rect.origin.x = std::numeric_limits<std::int32_t>::max();
        const auto overflow = ProjectUiVisualIndicators(state, surface, output);
        REQUIRE(overflow.HasError());
        CHECK(overflow.ErrorValue().code.Value() == UiErrors::HandleMalformed.code.Value());
        CHECK(output.front().transform == 42);
        surface.rect = {{0, 0}, {0, 2048}};
        CHECK(ProjectUiVisualIndicators(state, surface, {}).Value() == 0);
        surface.rect = {{0, 0}, {2048, 2048}};
        surface.opacity = 0.0F;
        CHECK(ProjectUiVisualIndicators(state, surface, {}).Value() == 0);
        surface.opacity = 1.0F;
        CHECK(ProjectUiVisualIndicators(UiVisualStateMask{UiVisualState::HighContrast}, surface, {}).Value() == 0);
    }
}  // namespace Horo::Runtime::Ui
