#include "Horo/Audio/AdaptiveMusicDefinition.h"
#include "Horo/Audio/AdaptiveMusicSequence.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <type_traits>

namespace Horo::Audio {
    namespace {
        using Status = AdaptiveMusicStatus;
        constexpr AudioMusicTarget Bar{AudioMusicQuantization::Bar, AudioMusicSegment::Intro};
        constexpr AudioMusicTarget Marker{AudioMusicQuantization::Marker, AudioMusicSegment::Transition, 9};

        template <class Id> Id Stable(const std::uint64_t number) {
            return Id::Create(number).Value();
        }

        template <class Id> Id Asset(const std::uint8_t marker) {
            std::array<std::uint8_t, 16> bytes{};
            bytes.back() = marker;
            return Id::Create(Assets::AssetId::FromBytes(bytes)).Value();
        }

        struct Score final {
            AdaptiveMusicStateId source = Stable<AdaptiveMusicStateId>(3);
            AdaptiveMusicStateId destination = Stable<AdaptiveMusicStateId>(4);
            AdaptiveMusicSegmentId opening = Stable<AdaptiveMusicSegmentId>(7);
            AdaptiveMusicSegmentId loop = Stable<AdaptiveMusicSegmentId>(8);
            AdaptiveMusicStemId melody = Stable<AdaptiveMusicStemId>(12);
            AdaptiveMusicStemId rhythm = Stable<AdaptiveMusicStemId>(13);
            AudioParameterId intensity = Stable<AudioParameterId>(24);
            AudioParameterId tension = Stable<AudioParameterId>(25);
            AdaptiveMusicRuleId basic = Stable<AdaptiveMusicRuleId>(1);
            AdaptiveMusicRuleId alternate = Stable<AdaptiveMusicRuleId>(10);
            AdaptiveMusicDefinition definition{Asset<AdaptiveMusicDefinitionId>(1),
                                               12,
                                               source,
                                               {{source, opening}, {destination, loop}},
                                               {{opening, {{melody, Asset<AudioClipId>(2), 0, 60}}},
                                                {loop,
                                                 {{melody, Asset<AudioClipId>(3), 10, 110}, {rhythm, Asset<AudioClipId>(4), 30, 130}}}},
                                               {{intensity, 0, 1, 0.25F}, {tension, -1, 1, 0}},
                                               {{basic, source, destination, Bar, AudioMusicFallback::Reject, 0, 0, {}},
                                                {alternate,
                                                 source,
                                                 destination,
                                                 Marker,
                                                 AudioMusicFallback::NextBoundary,
                                                 15,
                                                 5,
                                                 {{intensity, 0.5F, 1}, {tension, -1, 0}}}}};
            AdaptiveMusicRequest request{definition.id, definition.revision, source, destination};
        };

        TEST_CASE("Adaptive music rules refine only an orchestrator-selected state pair", "[audio][commands][music]") {
            Score score;
            REQUIRE(ValidateAdaptiveMusicDefinition(score.definition) == Status::Valid);
            const auto basic = SelectAdaptiveMusicRule(score.definition, score.request);
            REQUIRE(basic.status == Status::Selected);
            REQUIRE(basic.rule == score.basic);
            REQUIRE(basic.target == Bar);
            std::array values{AdaptiveMusicValue{score.intensity, 0.5F}};
            const auto matching = SelectAdaptiveMusicRule(score.definition, score.request, values);
            REQUIRE(matching.rule == score.alternate);
            REQUIRE(matching.segment == score.loop);
            REQUIRE(matching.target == Marker);
            REQUIRE(matching.fallback == AudioMusicFallback::NextBoundary);
            REQUIRE(matching.prefetchFrames == 15);
            const std::array excluded{AdaptiveMusicValue{score.intensity, 1}, AdaptiveMusicValue{score.tension, 0.25F}};
            REQUIRE(SelectAdaptiveMusicRule(score.definition, score.request, excluded).rule == score.basic);
            std::swap(score.request.from, score.request.to);
            REQUIRE(SelectAdaptiveMusicRule(score.definition, score.request, values).status == Status::NoMatch);
            REQUIRE(score.definition.entry == score.source);
        }

        TEST_CASE("Shared music segments do not merge requested state pairs or retain overrides", "[audio][commands][music]") {
            Score score;
            const auto other = Stable<AdaptiveMusicStateId>(5);
            const auto enter = Stable<AdaptiveMusicRuleId>(11);
            const auto leave = Stable<AdaptiveMusicRuleId>(12);
            auto &definition = score.definition;
            definition.states.push_back({other, score.loop});
            definition.rules.push_back({enter, score.source, other, Bar, AudioMusicFallback::Reject, 2, 10, {{score.intensity, 0.75F, 1}}});
            definition.rules.push_back({leave, other, score.destination, Marker, AudioMusicFallback::NextBoundary, 4, 20, {}});

            auto toOther = score.request;
            toOther.to = other;
            auto fromOther = score.request;
            fromOther.from = other;
            const std::array high{AdaptiveMusicValue{score.intensity, 1}};
            CHECK(SelectAdaptiveMusicRule(definition, score.request, high).rule == score.alternate);
            CHECK(SelectAdaptiveMusicRule(definition, toOther, high) ==
                  AdaptiveMusicSelection{Status::Selected, enter, score.loop, Bar, AudioMusicFallback::Reject, 2});
            CHECK(SelectAdaptiveMusicRule(definition, toOther).status == Status::NoMatch);
            CHECK(SelectAdaptiveMusicRule(definition, fromOther) ==
                  AdaptiveMusicSelection{Status::Selected, leave, score.loop, Marker, AudioMusicFallback::NextBoundary, 4});
            CHECK(SelectAdaptiveMusicRule(definition, score.request).rule == score.basic);
            CHECK(definition.entry == score.source);
        }

        TEST_CASE("Equal priorities use stable IDs independently of authoring and input order", "[audio][commands][music]") {
            Score score;
            auto competitor = score.definition.rules.back();
            competitor.id = Stable<AdaptiveMusicRuleId>(11);
            competitor.target = Bar;
            score.definition.rules.push_back(competitor);
            std::array values{AdaptiveMusicValue{score.intensity, 1}, AdaptiveMusicValue{score.tension, -1}};
            const auto selected = SelectAdaptiveMusicRule(score.definition, score.request, values);
            REQUIRE(selected.rule == score.alternate);
            std::ranges::reverse(values);
            std::ranges::reverse(score.definition.states);
            std::ranges::reverse(score.definition.segments);
            std::ranges::reverse(score.definition.parameters);
            std::ranges::reverse(score.definition.rules);
            std::ranges::reverse(score.definition.rules[1].conditions);
            REQUIRE(SelectAdaptiveMusicRule(score.definition, score.request, values) == selected);
        }

        TEST_CASE("Adaptive music hands off detached targets to the existing transport scheduler", "[audio][commands][music]") {
            STATIC_REQUIRE(std::is_trivially_copyable_v<AdaptiveMusicSelection>);
            Score score;
            const std::array values{AdaptiveMusicValue{score.intensity, 0.8F}};
            const auto selection = SelectAdaptiveMusicRule(score.definition, score.request, values);
            REQUIRE(selection.status == Status::Selected);
            score.definition.rules.clear();
            const auto owner = Stable<AudioRuntimeId>(42);
            const AudioCommandScope scope{owner, 7, {owner, 1, 3}};
            const AudioMusicTimeline timeline{{owner, 2, 4}, score.request.revision, scope, 8, 6, 48'000};
            const AudioSampleClock clock{owner, 7, 8, 6, 100, 48'000, {1, 0}};
            AudioMusicTransitionScheduler scheduler(timeline);
            const AudioMusicTransitionRequest request{{timeline, 1}, selection.target, 100, selection.prefetchFrames, selection.fallback};
            const std::array boundaries{AudioMusicBoundary{105, Marker}, AudioMusicBoundary{115, Bar}, AudioMusicBoundary{120, Marker}};
            const std::array commands{AudioCommand{scope, AudioStartVoiceCommand{{owner, 2, 1}}}};
            const auto scheduled = scheduler.Schedule(clock, request, boundaries, commands);
            REQUIRE(scheduled.status == AudioMusicTransitionStatus::DeferredPrefetch);
            REQUIRE(scheduled.sampleFrame == 120);
        }

        TEST_CASE("Adaptive music definitions reject broken ownership and stem geometry", "[audio][commands][music]") {
            Score score;
            auto &definition = score.definition;
            auto &stems = definition.segments.back().stems;
            auto expected = Status::InvalidStem;
            SECTION("definition must be versioned") {
                definition.revision = 0;
                expected = Status::InvalidDefinition;
            }
            SECTION("segment IDs are unique") {
                definition.segments.front().id = score.loop;
                expected = Status::InvalidSegment;
            }
            SECTION("entry state must exist") {
                definition.entry = Stable<AdaptiveMusicStateId>(77);
                expected = Status::InvalidState;
            }
            SECTION("state must resolve its segment") {
                definition.states.front().segment = {};
                expected = Status::InvalidState;
            }
            SECTION("stem IDs are unique within each segment") {
                stems.back().id = score.melody;
            }
            SECTION("trims preserve equal audible lengths") {
                --stems.back().end;
            }
            SECTION("inverted trim cannot wrap") {
                stems.back().begin = 131;
            }
            SECTION("clip cannot be missing") {
                stems.back().clip = {};
            }
            SECTION("gains must be finite") {
                stems.back().gain = std::numeric_limits<float>::quiet_NaN();
            }
            SECTION("stem groups obey the transport cap") {
                stems.resize(MaximumScheduledAudioCommands + 1);
                expected = Status::LimitExceeded;
            }
            SECTION("rule count is bounded before lookup") {
                definition.rules.resize(MaximumAdaptiveMusicRules + 1);
                expected = Status::LimitExceeded;
            }
            REQUIRE(ValidateAdaptiveMusicDefinition(definition) == expected);
            REQUIRE(SelectAdaptiveMusicRule(definition, score.request).status == expected);
        }

        TEST_CASE("Adaptive rules reject invalid target and condition data even on inactive paths", "[audio][commands][music]") {
            Score score;
            auto &rule = score.definition.rules.back();
            SECTION("duplicate rule") {
                rule.id = score.basic;
            }
            SECTION("unknown destination") {
                rule.to = Stable<AdaptiveMusicStateId>(77);
            }
            SECTION("marker missing identity") {
                rule.target.marker = 0;
            }
            SECTION("unknown scheduling fallback") {
                rule.fallback = static_cast<AudioMusicFallback>(255);
            }
            SECTION("conditions cannot escape the declared parameter range") {
                rule.conditions.front().minimum = -1;
            }
            SECTION("duplicate condition input") {
                rule.conditions.back().id = score.intensity;
                rule.conditions.back().minimum = 0.0F;
            }
            REQUIRE(ValidateAdaptiveMusicDefinition(score.definition) == Status::InvalidRule);
        }

        TEST_CASE("Authored domains and transient music snapshots are validated separately", "[audio][commands][music]") {
            Score score;
            auto &definition = score.definition;
            definition.parameters.front().defaultValue = std::numeric_limits<float>::infinity();
            REQUIRE(ValidateAdaptiveMusicDefinition(definition) == Status::InvalidParameter);
            definition.parameters.front().defaultValue = 0.5F;
            const std::array duplicate{AdaptiveMusicValue{score.intensity, 1}, AdaptiveMusicValue{score.intensity, 0}};
            REQUIRE(SelectAdaptiveMusicRule(definition, score.request, duplicate).status == Status::InvalidRequest);
            for (const float invalid : {-0.01F, 1.01F, std::numeric_limits<float>::quiet_NaN()}) {
                const std::array values{AdaptiveMusicValue{score.intensity, invalid}};
                REQUIRE(SelectAdaptiveMusicRule(definition, score.request, values).status == Status::InvalidRequest);
            }
            ++score.request.revision;
            REQUIRE(SelectAdaptiveMusicRule(definition, score.request).status == Status::StaleDefinition);
            --score.request.revision;
            score.request.definition = Asset<AdaptiveMusicDefinitionId>(99);
            REQUIRE(SelectAdaptiveMusicRule(definition, score.request).status == Status::StaleDefinition);
        }

        using Step = AdaptiveMusicSequenceStatus;
        constexpr std::array Targets{Bar, Marker};

        /** @brief The playlist returns deterministically. At entry, choose exit or repeat with integer odds of 1:3. */
        Score BranchingScore() {
            Score score;
            auto &rules = score.definition.rules;
            rules.resize(1);
            rules.push_back({score.alternate, score.source, score.source, Marker, AudioMusicFallback::Reject, 0, 0, {}, 3});
            rules.push_back({Stable<AdaptiveMusicRuleId>(11), score.destination, score.source, Bar});
            return score;
        }

        TEST_CASE("Weighted branches reproduce across authored ordering, retries and deterministic playlist returns",
                  "[audio][music][sequence]") {
            auto score = BranchingScore();
            auto reversed = score.definition;
            std::ranges::reverse(reversed.rules);
            std::ranges::reverse(reversed.states);
            std::ranges::reverse(reversed.segments);
            AdaptiveMusicSequence first{score.definition, 5489};
            AdaptiveMusicSequence second{reversed, 5489};
            // Standard MT19937 words modulo four. Only ticket zero exits this section.
            constexpr std::array exits{true, false, false, false, true, false, false, false, false, false};
            std::uint64_t tick{};
            for (const bool exit : exits) {
                REQUIRE(first.Advance(score.definition, tick, {}).status == Step::Blocked);
                auto speculative = first;
                const auto discarded = speculative.Advance(score.definition, tick, Targets);
                const auto choice = first.Advance(score.definition, tick, Targets);
                REQUIRE(choice.status == Step::Selected);
                CHECK(choice == discarded);
                CHECK(choice == second.Advance(reversed, tick, Targets));
                CHECK(choice.destination == (exit ? score.destination : score.source));
                CHECK(choice.policy.rule == (exit ? score.basic : score.alternate));
                CHECK(choice.policy.segment == (exit ? score.loop : score.opening));
                if (exit) {
                    ++tick;
                    const auto back = first.Advance(score.definition, tick, Targets);
                    REQUIRE(back.status == Step::Selected);
                    CHECK(back == second.Advance(reversed, tick, Targets));
                    CHECK(back.destination == score.source);
                }
                ++tick;
            }
        }

        TEST_CASE("Compatible policy preserves pair priority and commits the terminal section once", "[audio][music][sequence]") {
            Score score;
            const std::array values{AdaptiveMusicValue{score.intensity, 0.75F}};
            AdaptiveMusicSequence cursor{score.definition, 1};
            const std::array bars{Bar};
            CHECK(cursor.Advance(score.definition, 10, bars, values).status == Step::Blocked);
            CHECK(cursor.Current() == score.source);
            const auto step = cursor.Advance(score.definition, 10, Targets, values);
            REQUIRE(step.status == Step::Selected);
            CHECK(step.policy == SelectAdaptiveMusicRule(score.definition, score.request, values));
            CHECK(step.policy.fallback == AudioMusicFallback::NextBoundary);
            CHECK(step.policy.prefetchFrames == 15);
            CHECK(cursor.Current() == score.destination);
            const auto end = cursor.Advance(score.definition, 11, Targets);
            CHECK(end.status == Step::Terminal);
            CHECK_FALSE(end.destination.IsValid());
            CHECK_FALSE(end.policy.rule.IsValid());
            CHECK(cursor.Advance(score.definition, 12, {}).status == Step::Terminal);
        }

        TEST_CASE("Cooldown survives reordered rules and exact unsigned tick limits", "[audio][music][sequence]") {
            auto score = BranchingScore();
            score.definition.rules[1].cooldownTicks = 4;
            const std::array repeat{Marker};
            const auto last = std::numeric_limits<std::uint64_t>::max();
            AdaptiveMusicSequence cursor{score.definition, 1};
            REQUIRE(cursor.Advance(score.definition, last - 4, repeat).status == Step::Selected);
            std::ranges::reverse(score.definition.rules);
            CHECK(cursor.Advance(score.definition, last - 5, repeat).status == Step::Stale);
            CHECK(cursor.Advance(score.definition, last - 1, repeat).status == Step::Blocked);
            auto alternative = cursor;
            CHECK(alternative.Advance(score.definition, last - 1, Targets).destination == score.destination);
            CHECK(cursor.Advance(score.definition, last, repeat).status == Step::Selected);
            CHECK(cursor.Advance(score.definition, last, repeat).status == Step::Blocked);
        }

        TEST_CASE("Invalid edges, disconnected cycles and stale revisions cannot move the transport", "[audio][music][sequence]") {
            const Score score;
            AdaptiveMusicSequence cursor{score.definition, 42};
            auto graph = score.definition;
            graph.rules.front().to = Stable<AdaptiveMusicStateId>(99);
            CHECK(cursor.Advance(graph, 1, Targets).status == Step::InvalidGraph);
            graph = score.definition;
            graph.rules.front().weight = 0;
            CHECK(ValidateAdaptiveMusicDefinition(graph) == Status::InvalidRule);
            CHECK(SelectAdaptiveMusicRule(graph, score.request).status == Status::InvalidRule);
            CHECK(cursor.Advance(graph, 1, Targets).status == Step::InvalidGraph);
            graph = score.definition;
            const auto isolated = Stable<AdaptiveMusicStateId>(90);
            graph.states.push_back({isolated, score.loop});
            graph.rules.push_back({Stable<AdaptiveMusicRuleId>(80), isolated, isolated, Bar});
            CHECK(cursor.Advance(graph, 1, Targets).status == Step::Unreachable);
            ++graph.revision;
            CHECK(cursor.Advance(graph, 1, Targets).status == Step::Stale);
            auto malformed = Targets;
            malformed[0].marker = 1;
            CHECK(cursor.Advance(score.definition, 1, malformed).status == Step::InvalidInput);
            const std::array invalid{AdaptiveMusicValue{score.intensity, 2}};
            CHECK(cursor.Advance(score.definition, 1, Targets, invalid).status == Step::InvalidInput);
            CHECK(cursor.Current() == score.source);
            CHECK(cursor.Advance(score.definition, 1, Targets).destination == score.destination);
        }

        TEST_CASE("A full graph accumulates maximum branch weights without truncating tickets", "[audio][music][sequence]") {
            Score score;
            auto &graph = score.definition;
            graph.states.clear();
            graph.rules.clear();
            for (std::size_t i = 0; i < MaximumAdaptiveMusicStates; ++i) {
                const auto state = Stable<AdaptiveMusicStateId>(score.source.Value() + i);
                graph.states.push_back({state, score.loop});
                graph.rules.push_back({Stable<AdaptiveMusicRuleId>(i + 1),
                                       score.source,
                                       state,
                                       Bar,
                                       AudioMusicFallback::Reject,
                                       0,
                                       0,
                                       {},
                                       std::numeric_limits<std::uint16_t>::max()});
            }
            AdaptiveMusicSequence cursor{graph, 5489};
            const auto selected = cursor.Advance(graph, 1, Targets);
            REQUIRE(selected.status == Step::Selected);
            constexpr std::uint64_t weight = std::numeric_limits<std::uint16_t>::max();
            constexpr auto ticket = 3'499'211'612ULL % (weight * MaximumAdaptiveMusicStates);
            CHECK(selected.destination == graph.states[ticket / weight].id);
            CHECK(selected.policy.rule == graph.rules[ticket / weight].id);
            CHECK(cursor.Advance(graph, 2, Targets).status == Step::Terminal);
        }
    }  // namespace
}  // namespace Horo::Audio
