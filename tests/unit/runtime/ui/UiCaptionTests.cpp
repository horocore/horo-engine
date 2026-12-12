#include "Horo/Runtime/Ui/UiCaptionSettings.h"
#include "Horo/Runtime/Ui/UiCaptions.h"
#include "UiAccessibilityTestUtils.h"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <limits>
#include <thread>

namespace Horo::Runtime::Ui {
    namespace {
        std::unique_ptr<CaptionCueQueue> Queue(const std::uint64_t session = 1,
                                               const CaptionProducerKind producer = CaptionProducerKind::Semantic) {
            auto text = LocalizedMessageRef::Create(UiMessageKey::Create("game.dialogue", "hello").Value(), {}, "Hello");
            return std::move(CaptionCueQueue::Create(session, {std::move(text).Value()}, producer)).Value();
        }

        CaptionCue Cue(const std::uint64_t sequence, const std::uint64_t start = 10) {
            return {{1, sequence}, CaptionCueKind::Dialogue, 0, 1, start, 20};
        }

        ConfigurationSchema CaptionSchema(const bool validate = true) {
            ConfigurationSchema schema;
            for (auto descriptor : MakeCaptionSettingsContribution().settings) {
                if (!validate)
                    descriptor.validation = {};
                REQUIRE(schema.Register(descriptor).HasValue());
            }
            REQUIRE(schema.Seal().HasValue());
            return schema;
        }
    }  // namespace

    TEST_CASE("Caption callback transport does not allocate or reclaim catalog text", "[runtime_ui][captions][allocation]") {
        auto queue = Queue();
        const auto cue = Cue(1);
        CaptionCue consumed;
        const auto before = accessibilityAllocations.load();
        const auto admission = queue->TryEnqueue(cue);
        const auto dequeued = queue->TryDequeue(consumed);
        const auto after = accessibilityAllocations.load();
        REQUIRE(admission == CaptionAdmission::Accepted);
        REQUIRE(dequeued);
        REQUIRE(after == before);
    }

    TEST_CASE("Withdrawing a caption preserves other cues and consumes its sequence", "[runtime_ui][captions]") {
        CaptionTimeline timeline;
        REQUIRE(timeline.Reset(1).HasValue());
        auto queue = Queue();
        REQUIRE(queue->TryEnqueue(Cue(1)) == CaptionAdmission::Accepted);
        REQUIRE(queue->TryEnqueue(Cue(2)) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*queue) == 0);
        CHECK_FALSE(timeline.Withdraw({2, 1}));
        REQUIRE(timeline.Withdraw(Cue(1).id));
        REQUIRE(queue->TryEnqueue(Cue(1)) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*queue) == 0);
        REQUIRE(timeline.Cues().size() == 1);
        CHECK(timeline.Cues().front().cue.id == Cue(2).id);
    }

    TEST_CASE("Audio timing observations cannot create, replace or restart semantic captions", "[runtime_ui][captions][audio]") {
        CaptionTimeline timeline;
        REQUIRE(timeline.Reset(1).HasValue());
        const std::array<CaptionTimingObservation, 1> observed{{{{1, 1}, 12}}};
        REQUIRE(timeline.ObserveAudioTiming(observed).Value() == 0);
        auto semantic = Queue();
        REQUIRE(semantic->TryEnqueue(Cue(1)) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*semantic) == 0);
        REQUIRE(timeline.ObserveAudioTiming(observed).Value() == 1);
        REQUIRE(timeline.ObserveAudioTiming(observed).Value() == 0);
        REQUIRE(timeline.Cues()[0].cue.startTick == 10);
        REQUIRE(timeline.Cues()[0].observedAudioStart == 12);
        auto audio = Queue(1, CaptionProducerKind::AudioOnly);
        REQUIRE(audio->TryEnqueue(Cue(2)) == CaptionAdmission::Invalid);
        auto sound = Cue(2);
        sound.kind = CaptionCueKind::Sound;
        REQUIRE(audio->TryEnqueue(sound) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*audio) == 0);
        const std::array<CaptionTimingObservation, 2> other{{{{1, 2}, 13}, {{2, 1}, 13}}};
        REQUIRE(timeline.ObserveAudioTiming(other).Value() == 0);
        timeline.BeginFrame(30);
        REQUIRE(timeline.Cues().empty());
        REQUIRE(timeline.ObserveAudioTiming(observed).Value() == 0);
        const std::array<CaptionTimingObservation, MaximumCaptionCues + 1> oversized{};
        REQUIRE(timeline.ObserveAudioTiming(oversized).HasError());
    }

    TEST_CASE("Caption appearance applies one complete live configuration revision", "[runtime_ui][captions][configuration]") {
        const auto schema = CaptionSchema();
        ConfigurationResolutionRequest inputs;
        const auto first = CaptionSettingsSnapshot::Capture(ConfigurationResolver::Resolve(schema, inputs, 1).Value());
        REQUIRE(first.HasValue());
        REQUIRE_FALSE(first.Value().Appearance().enabled);
        inputs.user.emplace(SettingKey{"accessibility.captions.enabled"}, ConfigurationInputValue{true, {}});
        inputs.user.emplace(SettingKey{"accessibility.captions.font_size"}, ConfigurationInputValue{std::int64_t{1500}, {}});
        inputs.user.emplace(SettingKey{"accessibility.captions.background_opacity"}, ConfigurationInputValue{std::int64_t{500}, {}});
        inputs.user.emplace(SettingKey{"accessibility.captions.text_color"}, ConfigurationInputValue{std::int64_t{0xff0000ff}, {}});
        inputs.user.emplace(SettingKey{"accessibility.captions.position"}, ConfigurationInputValue{std::int64_t{1}, {}});
        inputs.user.emplace(SettingKey{"accessibility.captions.show_speaker"}, ConfigurationInputValue{false, {}});
        const auto second = CaptionSettingsSnapshot::Capture(ConfigurationResolver::Resolve(schema, inputs, 2).Value());
        REQUIRE(second.HasValue());
        const auto &appearance = second.Value().Appearance();
        REQUIRE(second.Value().Revision() == 2);
        REQUIRE(appearance.enabled);
        REQUIRE(appearance.fontScale == 1.5F);
        REQUIRE(appearance.backgroundOpacity == 0.5F);
        REQUIRE(appearance.textColor == std::array<float, 4>{1, 0, 0, 1});
        REQUIRE(appearance.position == CaptionPosition::Top);
        REQUIRE_FALSE(appearance.showSpeaker);
        REQUIRE(first.Value().Revision() == 1);
        REQUIRE(first.Value().Appearance().fontScale == 1);
        inputs.user[SettingKey{"accessibility.captions.font_size"}].value = std::int64_t{499};
        CHECK(ConfigurationResolver::Resolve(schema, inputs, 3).HasError());
        const auto malformed = ConfigurationResolver::Resolve(CaptionSchema(false), inputs, 3);
        REQUIRE(malformed.HasValue());
        REQUIRE(CaptionSettingsSnapshot::Capture(malformed.Value()).HasError());
    }

    TEST_CASE("Caption appearance rejects out-of-range edits before publication", "[runtime_ui][captions][configuration]") {
        ConfigurationService service{CaptionSchema()};
        const auto initial = service.Snapshot();
        const SettingKey enabled{"accessibility.captions.enabled"};
        const auto check = [&](const char *name, const std::int64_t minimum, const std::int64_t maximum) {
            INFO(name);
            const SettingKey key{name};
            for (const auto invalid : {minimum - 1, maximum + 1}) {
                const ConfigurationDraft draft{.baseRevision = initial.Revision(),
                                               .proposedValues = {{enabled, true}, {key, invalid}},
                                               .source = ConfigurationSource::User};
                REQUIRE(service.Commit(draft).HasError());
                CHECK(service.Snapshot().Revision() == initial.Revision());
            }
        };
        check("accessibility.captions.font_size", 500, 3000);
        check("accessibility.captions.text_color", 0, 0xffffffffLL);
        check("accessibility.captions.background_color", 0, 0xffffffffLL);
        check("accessibility.captions.background_opacity", 0, 1000);
        check("accessibility.captions.position", 0, 2);
        check("accessibility.captions.safe_area_margin_percent", 0, 25000);
        const auto retained = CaptionSettingsSnapshot::Capture(service.Snapshot());
        REQUIRE(retained.HasValue());
        CHECK_FALSE(retained.Value().Appearance().enabled);
    }

    TEST_CASE("Caption appearance changes use only supported next-frame sources", "[runtime_ui][captions][configuration]") {
        const auto settings = MakeCaptionSettingsContribution().settings;
        REQUIRE(settings.size() == 10);
        for (const auto &setting : settings) {
            CHECK(setting.scope == SettingScope::User);
            CHECK(setting.reloadPolicy == ReloadPolicy::NextFrame);
            for (const auto source : {ConfigurationSource::Invocation, ConfigurationSource::Session, ConfigurationSource::User,
                                      ConfigurationSource::PackagedProfile})
                CHECK(ConfigurationSchema::AllowsSource(setting, source));
            CHECK_FALSE(ConfigurationSchema::AllowsSource(setting, ConfigurationSource::Environment));
            CHECK_FALSE(ConfigurationSchema::AllowsSource(setting, ConfigurationSource::Project));
        }
    }

    TEST_CASE("Caption user settings survive temporary overrides with exact wire units", "[runtime_ui][captions][configuration]") {
        const auto schema = CaptionSchema();
        const SettingKey size{"accessibility.captions.font_size"};
        const SettingKey speaker{"accessibility.captions.show_speaker"};
        const SettingKey margin{"accessibility.captions.safe_area_margin_percent"};
        ConfigurationResolutionRequest inputs;
        inputs.packagedProfile[size].value = std::int64_t{500};
        inputs.user[size].value = std::int64_t{1250};
        inputs.user[speaker].value = false;
        inputs.user[margin].value = std::int64_t{5375};
        inputs.user[SettingKey{"accessibility.captions.background_color"}].value = std::int64_t{0xff0000ff};
        inputs.user[SettingKey{"accessibility.captions.position"}].value = std::int64_t{2};
        inputs.user[SettingKey{"accessibility.captions.show_directional_indicators"}].value = true;
        inputs.session[size].value = std::int64_t{2000};
        inputs.session[speaker].value = true;
        inputs.invocation[size].value = std::int64_t{3000};
        inputs.invocation[margin].value = std::int64_t{25000};
        const auto resolved = ConfigurationResolver::Resolve(schema, inputs, 1);
        REQUIRE(resolved.HasValue());
        const auto live = CaptionSettingsSnapshot::Capture(resolved.Value());
        REQUIRE(live.HasValue());
        CHECK(live.Value().Appearance().fontScale == 3.0F);
        CHECK(live.Value().Appearance().showSpeaker);
        CHECK(live.Value().Appearance().safeAreaMarginPercent == 25.0F);

        const auto saved = resolved.Value().SourceToJson(ConfigurationSource::User);
        const auto user = ConfigurationResolver::ParseDocument(schema, saved, "user");
        REQUIRE(user.HasValue());
        const auto restored = ConfigurationResolver::Resolve(schema, {.user = user.Value()}, 2);
        REQUIRE(restored.HasValue());
        const auto snapshot = CaptionSettingsSnapshot::Capture(restored.Value());
        REQUIRE(snapshot.HasValue());
        const auto &appearance = snapshot.Value().Appearance();
        CHECK(appearance.fontScale == 1.25F);
        CHECK_FALSE(appearance.showSpeaker);
        CHECK(appearance.safeAreaMarginPercent == 5.375F);
        CHECK(appearance.backgroundColor == std::array<float, 4>{1, 0, 0, 1});
        CHECK(appearance.position == CaptionPosition::FollowSpeaker);
        CHECK(appearance.showDirectionalIndicators);

        inputs.user[size].value = std::int64_t{499};
        CHECK(ConfigurationResolver::Resolve(schema, inputs, 3).HasError());
    }

    TEST_CASE("Caption safe areas preserve measured typography on reference aspect ratios", "[runtime_ui][captions][layout]") {
        CaptionAppearance appearance;
        appearance.enabled = true;
        const std::array<CaptionMeasuredCue, 2> text{{{{1, 1}, {320 * 64, 40 * 64}, {}}, {{1, 2}, {320 * 64, 40 * 64}, {}}}};
        for (const auto extent : {UiLogicalExtent{1920 * 64, 1080 * 64}, UiLogicalExtent{1024 * 64, 768 * 64},
                                  UiLogicalExtent{2560 * 64, 1080 * 64}, UiLogicalExtent{720 * 64, 1280 * 64}}) {
            const UiLogicalRect viewport{{0, 0}, extent};
            for (const auto anchor : {CaptionPosition::Top, CaptionPosition::Bottom}) {
                appearance.position = anchor;
                const auto result = ArrangeCaptions(viewport, appearance, text);
                REQUIRE(result.HasValue());
                REQUIRE(result.Value().count == 2);
                REQUIRE(result.Value().unplaced == 0);
                const auto &safe = result.Value().safeArea;
                for (std::size_t i = 0; i < result.Value().count; ++i) {
                    const auto &rect = result.Value().placements[i].bounds;
                    REQUIRE(rect.extent == text[i].extent);
                    REQUIRE(rect.origin.x >= safe.origin.x);
                    REQUIRE(rect.origin.y >= safe.origin.y);
                    REQUIRE(rect.origin.x + rect.extent.width <= safe.origin.x + safe.extent.width);
                    REQUIRE(rect.origin.y + rect.extent.height <= safe.origin.y + safe.extent.height);
                }
                REQUIRE(result.Value().placements[0].bounds.origin.y != result.Value().placements[1].bounds.origin.y);
            }
        }
        appearance.position = CaptionPosition::FollowSpeaker;
        const std::array<CaptionMeasuredCue, 1> speaker{{{{1, 1}, {320 * 64, 40 * 64}, UiLogicalPoint{-1000, 1000000}}}};
        const auto followed = ArrangeCaptions({{0, 0}, {640 * 64, 480 * 64}}, appearance, speaker);
        REQUIRE(followed.HasValue());
        REQUIRE(followed.Value().placements[0].bounds.origin.x == followed.Value().safeArea.origin.x);
        REQUIRE(followed.Value().placements[0].bounds.origin.y + 40 * 64 ==
                followed.Value().safeArea.origin.y + followed.Value().safeArea.extent.height);
        const auto narrow = ArrangeCaptions({{0, 0}, {100 * 64, 80 * 64}}, appearance, text);
        REQUIRE(narrow.HasValue());
        REQUIRE(narrow.Value().count == 0);
        REQUIRE(narrow.Value().unplaced == 2);
        appearance.fontScale = std::numeric_limits<float>::quiet_NaN();
        REQUIRE(ArrangeCaptions({{0, 0}, {100, 100}}, appearance, text).HasError());
    }

    TEST_CASE("Configured fractional margins keep exact-fit captions inside offset viewports", "[runtime_ui][captions][layout]") {
        const auto schema = CaptionSchema();
        ConfigurationResolutionRequest inputs;
        inputs.user.emplace(SettingKey{"accessibility.captions.enabled"}, ConfigurationInputValue{true, {}});
        inputs.user.emplace(SettingKey{"accessibility.captions.safe_area_margin_percent"}, ConfigurationInputValue{std::int64_t{5300}, {}});
        const auto settings = CaptionSettingsSnapshot::Capture(ConfigurationResolver::Resolve(schema, inputs, 1).Value());
        REQUIRE(settings.HasValue());

        struct ViewportCase {
            UiLogicalExtent extent;
            UiLogicalPoint inset;
        };
        // At 5.3%, integral 1/64 DIP insets stay exact and fractional ones round inward.
        for (const auto &[extent, inset] : {ViewportCase{{320 * 64, 500 * 64}, {1086, 1696}},
                                           ViewportCase{{375 * 64, 812 * 64}, {1272, 2755}},
                                           ViewportCase{{2500 * 64, 1080 * 64}, {8480, 3664}}}) {
            CAPTURE(extent.width, extent.height);
            const UiLogicalRect viewport{{-100, 25}, extent};
            const UiLogicalRect expected{{viewport.origin.x + inset.x, viewport.origin.y + inset.y},
                                         {extent.width - 2 * inset.x, extent.height - 2 * inset.y}};
            const std::array cues{CaptionMeasuredCue{{1, 1}, expected.extent, {}}};
            const auto layout = ArrangeCaptions(viewport, settings.Value().Appearance(), cues);
            REQUIRE(layout.HasValue());
            CHECK(layout.Value().safeArea == expected);
            CHECK(layout.Value().count == 1);
            CHECK(layout.Value().unplaced == 0);
            CHECK(layout.Value().placements.front().bounds == expected);

            auto larger = settings.Value().Appearance();
            larger.safeAreaMarginPercent = std::nextafter(larger.safeAreaMarginPercent, 25.0F);
            const auto reduced = ArrangeCaptions(viewport, larger, cues);
            REQUIRE(reduced.HasValue());
            CHECK(reduced.Value().unplaced == 1);
        }
    }

    TEST_CASE("Speaker-following captions avoid shared anchors and unanchored captions within the safe area",
              "[runtime_ui][captions][layout]") {
        CaptionAppearance appearance;
        appearance.enabled = true;
        appearance.position = CaptionPosition::FollowSpeaker;
        appearance.safeAreaMarginPercent = 0;
        constexpr UiLogicalExtent CueSize{60, 20};
        constexpr UiLogicalPoint Speaker{60, 40};
        const std::array cues{
            CaptionMeasuredCue{{1, 1}, CueSize, Speaker}, CaptionMeasuredCue{{1, 2}, CueSize, Speaker},
            CaptionMeasuredCue{{1, 3}, CueSize, {}},      CaptionMeasuredCue{{1, 4}, CueSize, Speaker},
            CaptionMeasuredCue{{1, 5}, CueSize, {}},      CaptionMeasuredCue{{1, 6}, {15, 20}, UiLogicalPoint{5, 40}},
        };
        const auto layout = ArrangeCaptions({{0, 0}, {120, 80}}, appearance, cues);
        REQUIRE(layout.HasValue());
        const auto &placed = layout.Value().placements;
        REQUIRE(layout.Value().count == 5);
        CHECK(layout.Value().unplaced == 1);
        CHECK(placed[0].bounds.origin == UiLogicalPoint{30, 40});
        CHECK(placed[1].bounds.origin == UiLogicalPoint{30, 20});
        CHECK(placed[2].bounds.origin == UiLogicalPoint{30, 60});
        CHECK(placed[3].bounds.origin == UiLogicalPoint{30, 0});
        CHECK(placed[4].cue == cues.back().cue);
        CHECK(placed[4].bounds.origin == UiLogicalPoint{0, 40});
    }

    TEST_CASE("Captions remain eligible independently of audio and keep localized catalog ownership", "[runtime_ui][captions]") {
        CaptionTimeline timeline;
        REQUIRE(timeline.Reset(1).HasValue());
        timeline.BeginFrame(10);
        {
            auto semantic = Queue();
            REQUIRE(semantic->TryEnqueue(Cue(1)) == CaptionAdmission::Accepted);
            REQUIRE(timeline.Drain(*semantic) == 0);
        }
        REQUIRE(timeline.Cues().size() == 1);
        const auto &catalog = *timeline.Cues()[0].catalog;
        REQUIRE(catalog[0].Key().Canonical() == "game.dialogue:hello");
        REQUIRE(catalog[0].FallbackText() == "Hello");
        auto audio = Queue();
        REQUIRE(audio->TryEnqueue(Cue(1, 20)) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*audio) == 0);
        REQUIRE(timeline.Cues().size() == 1);
        REQUIRE(timeline.Cues()[0].cue.startTick == 10);
        timeline.BeginFrame(30);
        REQUIRE(timeline.Cues().empty());
        REQUIRE(audio->TryEnqueue(Cue(1, 30)) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*audio) == 0);
        REQUIRE(timeline.Cues().empty());
    }

    TEST_CASE("Caption queues reject invalid values, stale sessions and overflow without replacing accepted data",
              "[runtime_ui][captions]") {
        auto queue = Queue();
        auto invalid = Cue(1);
        invalid.id.session = 2;
        REQUIRE(queue->TryEnqueue(invalid) == CaptionAdmission::StaleSession);
        invalid = Cue(1);
        invalid.durationTicks = std::numeric_limits<std::uint64_t>::max();
        REQUIRE(queue->TryEnqueue(invalid) == CaptionAdmission::Invalid);
        invalid = Cue(1);
        invalid.text = 1;
        REQUIRE(queue->TryEnqueue(invalid) == CaptionAdmission::Invalid);
        for (std::size_t i = 1; i <= MaximumCaptionCues; ++i)
            REQUIRE(queue->TryEnqueue(Cue(i)) == CaptionAdmission::Accepted);
        REQUIRE(queue->TryEnqueue(Cue(33)) == CaptionAdmission::Full);
        REQUIRE(queue->Dropped() == 1);
        CaptionCue out;
        for (std::size_t i = 1; i <= MaximumCaptionCues; ++i) {
            REQUIRE(queue->TryDequeue(out));
            REQUIRE(out.id.sequence == i);
        }
        REQUIRE_FALSE(queue->TryDequeue(out));
        REQUIRE(queue->TryEnqueue(Cue(33)) == CaptionAdmission::Accepted);
    }

    TEST_CASE("Caption timeline orders pending cues and fences session, replay window and active capacity", "[runtime_ui][captions]") {
        auto queue = Queue();
        CaptionTimeline timeline;
        REQUIRE(timeline.Reset(1).HasValue());
        REQUIRE(queue->TryEnqueue(Cue(2, 20)) == CaptionAdmission::Accepted);
        REQUIRE(queue->TryEnqueue(Cue(1, 10)) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*queue) == 0);
        REQUIRE(timeline.Cues()[0].cue.id.sequence == 1);
        REQUIRE(timeline.Cues()[1].cue.id.sequence == 2);
        for (std::uint64_t i = 3; i <= 32; ++i)
            REQUIRE(queue->TryEnqueue(Cue(i)) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*queue) == 0);
        REQUIRE(queue->TryEnqueue(Cue(33)) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*queue) == 1);
        REQUIRE(timeline.Reset(1).HasError());
        REQUIRE(timeline.Cues().size() == 32);
        REQUIRE(timeline.Reset(2).HasValue());
        REQUIRE(queue->TryEnqueue(Cue(34)) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*queue) == 0);
        REQUIRE(timeline.Cues().empty());
        REQUIRE(timeline.Reset(1).HasError());
        CaptionTimeline replay;
        REQUIRE(replay.Reset(1).HasValue());
        REQUIRE(queue->TryEnqueue(Cue(100)) == CaptionAdmission::Accepted);
        REQUIRE(queue->TryEnqueue(Cue(1)) == CaptionAdmission::Accepted);
        REQUIRE(replay.Drain(*queue) == 0);
        REQUIRE(replay.Cues().size() == 1);
        replay.BeginFrame(11);
        replay.BeginFrame(10);
        REQUIRE(replay.Cues().empty());
        REQUIRE(replay.Reset(1).HasError());
    }

    TEST_CASE("An early caption drain preserves the next session's localized cues until activation", "[runtime_ui][captions]") {
        constexpr auto last = std::numeric_limits<std::uint64_t>::max();
        CaptionTimeline timeline;
        REQUIRE(timeline.Reset(last - 1).HasValue());
        auto previous = Queue(last - 1);
        auto cue = Cue(1, 0);
        cue.id.session = previous->Session();
        REQUIRE(previous->TryEnqueue(cue) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*previous) == 0);
        timeline.BeginFrame(1);

        auto next = Queue(timeline.NextSessionId());
        const std::weak_ptr catalog{next->Catalog()};
        cue.id = {next->Session(), 2};
        cue.startTick = last - 1;
        cue.durationTicks = 1;
        REQUIRE(next->TryEnqueue(cue) == CaptionAdmission::Accepted);
        SECTION("the prior session is still active") {}
        SECTION("backward time cancelled the prior session") {
            timeline.BeginFrame(0);
        }
        SECTION("the prior session was explicitly cancelled") {
            REQUIRE(timeline.Reset(0).HasValue());
        }
        const auto count = timeline.Cues().size();
        REQUIRE(timeline.Drain(*next) == 0);
        CHECK(timeline.Cues().size() == count);
        CHECK(timeline.NextSessionId() == last);

        REQUIRE(timeline.Reset(last).HasValue());
        CHECK(timeline.NextSessionId() == 0);
        auto stale = cue;
        stale.id.session = previous->Session();
        REQUIRE(previous->TryEnqueue(stale) == CaptionAdmission::Accepted);
        REQUIRE(timeline.Drain(*previous) == 0);
        CHECK_FALSE(previous->TryDequeue(stale));
        timeline.BeginFrame(last - 1);
        REQUIRE(timeline.Drain(*next) == 0);
        next.reset();
        REQUIRE(timeline.Cues().size() == 1);
        CHECK(timeline.Cues().front().cue.id == cue.id);
        CHECK(timeline.Cues().front().catalog == catalog.lock());
        timeline.BeginFrame(last);
        CHECK(timeline.Cues().empty());
        CHECK(catalog.expired());
        CHECK(timeline.Reset(1).HasError());
    }

    TEST_CASE("Caption SPSC transport preserves complete payloads across callback and UI threads", "[runtime_ui][captions][threading]") {
        auto queue = Queue();
        constexpr std::uint64_t total = 10000;
        std::jthread producer([&](const std::stop_token stop) {
            for (std::uint64_t i = 1; i <= total; ++i) {
                while (queue->TryEnqueue(Cue(i, i)) == CaptionAdmission::Full) {
                    if (stop.stop_requested())
                        return;
                    std::this_thread::yield();
                }
            }
        });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30};
        std::uint64_t received = 0;
        bool consistent = true;
        while (received < total) {
            CaptionCue cue;
            if (!queue->TryDequeue(cue)) {
                if (std::chrono::steady_clock::now() >= deadline)
                    break;
                std::this_thread::yield();
                continue;
            }
            ++received;
            consistent &= cue.id.sequence == received && cue.startTick == received && cue.speaker == 1;
        }
        producer.request_stop();
        producer.join();
        REQUIRE(received == total);
        REQUIRE(consistent);
    }
}  // namespace Horo::Runtime::Ui
