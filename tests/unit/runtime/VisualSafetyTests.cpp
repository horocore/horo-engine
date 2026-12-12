#include "Horo/Accessibility/VisualSafety.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Accessibility {
    namespace {
        ConfigurationSchema SafetySchema(const bool validate = true) {
            ConfigurationSchema schema;
            for (auto descriptor : MakeVisualSafetyContribution().settings) {
                if (!validate)
                    descriptor.validation = {};
                REQUIRE(schema.Register(descriptor).HasValue());
            }
            REQUIRE(schema.Seal().HasValue());
            return schema;
        }
    }  // namespace

    TEST_CASE("Visual safety captures one revision and suppresses tagged effects independently of graphics quality",
              "[accessibility][safety]") {
        const auto schema = SafetySchema();
        ConfigurationResolutionRequest inputs;
        const auto initial = VisualSafetySnapshot::Capture(ConfigurationResolver::Resolve(schema, inputs, 1).Value());
        REQUIRE(initial.HasValue());
        REQUIRE(initial.Value().Scale(VisualEffectIntent::CameraShake) == 1);
        inputs.user.emplace(SettingKey{"accessibility.visual.safety.reduce_motion"}, ConfigurationInputValue{true, {}});
        inputs.user.emplace(SettingKey{"accessibility.visual.safety.flash_suppression"}, ConfigurationInputValue{true, {}});
        const auto next = VisualSafetySnapshot::Capture(ConfigurationResolver::Resolve(schema, inputs, 2).Value());
        REQUIRE(next.HasValue());
        REQUIRE(next.Value().Revision() == 2);
        REQUIRE(next.Value().ReduceMotion());
        REQUIRE(next.Value().SuppressFlash());
        REQUIRE(next.Value().Scale(VisualEffectIntent::CameraShake) == 0);
        REQUIRE(next.Value().Scale(VisualEffectIntent::Flash) == 0);
        REQUIRE(next.Value().Scale(VisualEffectIntent::DecorativeMotion) == 0);
        REQUIRE(next.Value().Scale(VisualEffectIntent::EssentialMotion) == 1);
        REQUIRE(next.Value().Scale(static_cast<VisualEffectIntent>(255)) == 0);
        REQUIRE(initial.Value().Revision() == 1);
        REQUIRE(initial.Value().Scale(VisualEffectIntent::Flash) == 1);
        inputs.user.emplace(SettingKey{"accessibility.visual.safety.camera_shake_multiplier"},
                            ConfigurationInputValue{std::int64_t{-1}, {}});
        REQUIRE(ConfigurationResolver::Resolve(schema, inputs, 3).HasError());
        const auto malformed = ConfigurationResolver::Resolve(SafetySchema(false), inputs, 3);
        REQUIRE(malformed.HasValue());
        REQUIRE(VisualSafetySnapshot::Capture(malformed.Value()).HasError());
    }

    TEST_CASE("Reduce motion preserves fractional user shake and independent flash suppression across reload",
              "[accessibility][safety]") {
        const auto schema = SafetySchema();
        ConfigurationResolutionRequest inputs;
        inputs.user[SettingKey{"accessibility.visual.safety.camera_shake_multiplier"}].value = std::int64_t{375};
        inputs.user[SettingKey{"accessibility.visual.safety.flash_suppression"}].value = true;
        inputs.session[SettingKey{"accessibility.visual.safety.reduce_motion"}].value = true;
        const auto active = ConfigurationResolver::Resolve(schema, inputs, 1);
        REQUIRE(active.HasValue());
        const auto initial = VisualSafetySnapshot::Capture(active.Value());
        REQUIRE(initial.HasValue());
        CHECK(initial.Value().Scale(VisualEffectIntent::CameraShake) == 0);

        const auto saved = active.Value().SourceToJson(ConfigurationSource::User);
        const auto user = ConfigurationResolver::ParseDocument(schema, saved, "user");
        REQUIRE(user.HasValue());
        const auto next = ConfigurationResolver::Resolve(schema, {.user = user.Value()}, 2);
        REQUIRE(next.HasValue());
        const auto restored = VisualSafetySnapshot::Capture(next.Value());
        REQUIRE(restored.HasValue());
        CHECK_FALSE(restored.Value().ReduceMotion());
        CHECK(restored.Value().Scale(VisualEffectIntent::CameraShake) == 0.375F);
        CHECK(restored.Value().Scale(VisualEffectIntent::Flash) == 0);
        CHECK(initial.Value().Scale(VisualEffectIntent::CameraShake) == 0);
    }

    TEST_CASE("An invalid shake multiplier cannot partially replace motion and flash preferences", "[accessibility][safety]") {
        ConfigurationService service{SafetySchema()};
        const auto initial = service.Snapshot();
        const SettingKey multiplier{"accessibility.visual.safety.camera_shake_multiplier"};
        const SettingKey motion{"accessibility.visual.safety.reduce_motion"};
        const SettingKey flash{"accessibility.visual.safety.flash_suppression"};
        ConfigurationDraft draft{.baseRevision = initial.Revision(),
                                 .proposedValues = {{multiplier, std::int64_t{0}}, {motion, true}, {flash, true}},
                                 .source = ConfigurationSource::User};
        for (const std::int64_t invalid : {-1, 1001}) {
            auto rejected = draft;
            rejected.proposedValues.at(multiplier) = invalid;
            REQUIRE(service.Commit(rejected).HasError());
            const auto retained = VisualSafetySnapshot::Capture(service.Snapshot());
            REQUIRE(retained.HasValue());
            CHECK(retained.Value().Revision() == initial.Revision());
            CHECK_FALSE(retained.Value().ReduceMotion());
            CHECK_FALSE(retained.Value().SuppressFlash());
        }
        REQUIRE(service.Commit(draft).HasValue());
        const auto suppressed = VisualSafetySnapshot::Capture(service.Snapshot());
        REQUIRE(suppressed.HasValue());
        CHECK(suppressed.Value().Scale(VisualEffectIntent::Flash) == 0);
        CHECK(suppressed.Value().Scale(VisualEffectIntent::DecorativeMotion) == 0);
        draft.baseRevision = suppressed.Value().Revision();
        draft.proposedValues.at(multiplier) = std::int64_t{1000};
        draft.proposedValues.at(motion) = false;
        REQUIRE(service.Commit(draft).HasValue());
        const auto resumed = VisualSafetySnapshot::Capture(service.Snapshot());
        REQUIRE(resumed.HasValue());
        CHECK(resumed.Value().Scale(VisualEffectIntent::CameraShake) == 1);
        CHECK(resumed.Value().Scale(VisualEffectIntent::Flash) == 0);
        CHECK(suppressed.Value().Scale(VisualEffectIntent::CameraShake) == 0);
    }

}  // namespace Horo::Accessibility
