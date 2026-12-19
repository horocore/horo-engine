#include "Horo/Editor/AdaptiveMusicDocument.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Editor {
    namespace {
        using namespace Audio;
        using Status = AdaptiveMusicStatus;

        template <class Id> Id Stable(const std::uint64_t number) {
            return Id::Create(number).Value();
        }

        template <class Id> Id Asset(const std::uint8_t marker) {
            std::array<std::uint8_t, 16> bytes{};
            bytes.back() = marker;
            return Id::Create(Assets::AssetId::FromBytes(bytes)).Value();
        }

        struct Session final {
            DocumentIdentity identity{{DocumentKind::Asset, SourceDocumentId::Parse("audio/score.music").Value()},
                                      Stable<DocumentInstanceId>(1)};
            AdaptiveMusicStateId calm = Stable<AdaptiveMusicStateId>(1);
            AdaptiveMusicStateId chase = Stable<AdaptiveMusicStateId>(2);
            AdaptiveMusicSegmentId opening = Stable<AdaptiveMusicSegmentId>(1);
            AdaptiveMusicSegmentId loop = Stable<AdaptiveMusicSegmentId>(2);
            AdaptiveMusicStemId melody = Stable<AdaptiveMusicStemId>(1);
            AudioParameterId intensity = Stable<AudioParameterId>(1);
            AudioMusicTarget bar{AudioMusicQuantization::Bar, AudioMusicSegment::Intro};
            AudioMusicTarget marker{AudioMusicQuantization::Marker, AudioMusicSegment::Transition, 9};
            AdaptiveMusicDefinition score{Asset<AdaptiveMusicDefinitionId>(1),
                                          12,
                                          calm,
                                          {{calm, opening}, {chase, loop}},
                                          {{opening, {{melody, Asset<AudioClipId>(2), 0, 60}}},
                                           {loop,
                                            {{melody, Asset<AudioClipId>(3), 10, 110},
                                             {Stable<AdaptiveMusicStemId>(2), Asset<AudioClipId>(4), 20, 120}}}},
                                          {{intensity, 0, 1, 0.25F}},
                                          {{Stable<AdaptiveMusicRuleId>(1), calm, chase, bar, AudioMusicFallback::Reject, 0, 0, {}},
                                           {Stable<AdaptiveMusicRuleId>(2),
                                            calm,
                                            chase,
                                            marker,
                                            AudioMusicFallback::NextBoundary,
                                            15,
                                            5,
                                            {{intensity, 0.5F, 1}}}}};
            AudioRuntimeId owner = Stable<AudioRuntimeId>(42);
            AudioCommandScope scope{owner, 7, {owner, 1, 3}};
            std::array<AdaptiveMusicValue, 1> values{AdaptiveMusicValue{intensity, 0.8F}};
            std::array<AudioMusicBoundary, 3> boundaries{AudioMusicBoundary{105, marker}, AudioMusicBoundary{115, bar},
                                                         AudioMusicBoundary{120, marker}};
            std::array<AudioCommand, 1> commands{AudioCommand{scope, AudioStartVoiceCommand{{owner, 2, 1}}}};

            AdaptiveMusicSimulation Window(const std::uint64_t revision) const {
                return {{score.id, revision, calm, chase},
                        values,
                        {{owner, 2, 4}, revision, scope, 8, 6, 48'000},
                        {owner, 7, 8, 6, 100, 48'000, {1, 0}},
                        100,
                        boundaries,
                        commands};
            }
        };

        TEST_CASE("Score edits undo and redo with fresh clocks and production rule decisions", "[audio][authoring][music]") {
            Session session;
            auto document = AdaptiveMusicDocument::Open(session.identity, session.score);
            REQUIRE(document);
            const auto instance = session.identity.instance;
            const auto verify = [&](const std::uint64_t revision, const std::uint64_t frame) {
                const auto window = session.Window(revision);
                const auto preview = document->Preview(instance, window);
                CHECK(preview.revision == revision);
                CHECK(preview.instance == instance);
                CHECK(preview.clock.sampleFrame == 100);
                CHECK(preview.selection == SelectAdaptiveMusicRule(document->Source(), window.request, window.values));
                REQUIRE(preview.selection.status == Status::Selected);
                REQUIRE(preview.transition);
                CHECK(preview.transition->sampleFrame == frame);
                const auto expected = frame == 120 ? AudioMusicTransitionStatus::DeferredPrefetch : AudioMusicTransitionStatus::Scheduled;
                CHECK(preview.transition->status == expected);
            };
            verify(12, 120);
            auto edit = session.score.rules.back();
            edit.conditions.front().minimum = 0.9F;
            REQUIRE(document->Apply(instance, 12, edit) == Status::Valid);
            edit.conditions.clear();
            verify(13, 115);
            CHECK_FALSE(document->Preview(instance, session.Window(12)).transition);
            REQUIRE(document->Undo(instance, 13) == Status::Valid);
            verify(14, 120);
            REQUIRE(document->Redo(instance, 14) == Status::Valid);
            verify(15, 115);
            REQUIRE(document->Undo(instance, 15) == Status::Valid);
            auto segment = session.score.segments.back();
            ++segment.stems.front().end;
            CHECK(document->Apply(instance, 16, segment) == Status::InvalidStem);
            verify(16, 120);
            REQUIRE(document->Redo(instance, 16) == Status::Valid);
            verify(17, 115);
            REQUIRE(document->Undo(instance, 17) == Status::Valid);
            segment = session.score.segments.back();
            segment.stems.front().gain = 0.125F;
            REQUIRE(document->Apply(instance, 18, segment) == Status::Valid);
            CHECK(document->Redo(instance, 19) == Status::InvalidRequest);
            CHECK(document->Source().segments.back().stems.front().gain == 0.125F);
            REQUIRE(document->Undo(instance, 19) == Status::Valid);
            CHECK(document->Source().segments.back().stems.front().gain == 1.0F);
        }

        TEST_CASE("Score preview follows edited defaults across undo without retaining temporary overrides", "[audio][authoring][music]") {
            Session session;
            const auto instance = session.identity.instance;
            auto document = AdaptiveMusicDocument::Open(session.identity, session.score);
            REQUIRE(document);
            const auto verify = [&](std::uint64_t revision, std::uint64_t expectedFrame) {
                auto window = session.Window(revision);
                window.values = {};
                const auto preview = document->Preview(instance, window);
                CHECK(preview.selection == SelectAdaptiveMusicRule(document->Source(), window.request, window.values));
                REQUIRE(preview.transition);
                CHECK(preview.transition->sampleFrame == expectedFrame);
            };

            verify(12, 115);
            auto parameter = session.score.parameters.front();
            parameter.defaultValue = 0.5F;
            REQUIRE(document->Apply(instance, 12, parameter) == Status::Valid);
            verify(13, 120);
            session.values.front().value = 0.0F;
            const auto temporary = document->Preview(instance, session.Window(13));
            REQUIRE(temporary.transition);
            CHECK(temporary.transition->sampleFrame == 115);
            verify(13, 120);
            REQUIRE(document->Undo(instance, 13) == Status::Valid);
            verify(14, 115);
            REQUIRE(document->Redo(instance, 14) == Status::Valid);
            verify(15, 120);
        }

        TEST_CASE("Score simulation rejects stale inputs and never consumes a transport reservation", "[audio][authoring][music]") {
            Session session;
            auto document = AdaptiveMusicDocument::Open(session.identity, session.score);
            REQUIRE(document);
            const auto instance = session.identity.instance;
            const auto other = Stable<DocumentInstanceId>(2);
            auto window = session.Window(12);
            CHECK(document->Preview(other, window).selection.status == Status::StaleDefinition);
            CHECK(document->Apply(other, 12, session.score.rules.front()) == Status::StaleDefinition);
            CHECK(document->Undo(instance, 11) == Status::StaleDefinition);
            window.clock.state = AudioSampleClockState::Paused;
            const auto paused = document->Preview(instance, window);
            REQUIRE(paused.transition);
            CHECK(paused.transition->status == AudioMusicTransitionStatus::Paused);
            window.clock.state = AudioSampleClockState::Running;
            for (int attempt = 0; attempt < 2; ++attempt) {
                const auto again = document->Preview(instance, window);
                REQUIRE(again.transition);
                CHECK(again.transition->sampleFrame == 120);
            }
            session.values.front().value = 2.0F;
            CHECK_FALSE(document->Preview(instance, window).transition);
            CHECK(document->Source().revision == 12);
            CHECK(document->Undo(instance, 12) == Status::InvalidRequest);
        }

        TEST_CASE("Score commands bound history and reject invalid identities or revision exhaustion", "[audio][authoring][music]") {
            Session session;
            const auto instance = session.identity.instance;
            CHECK_FALSE(AdaptiveMusicDocument::Open({}, session.score));
            auto document = AdaptiveMusicDocument::Open(session.identity, session.score);
            REQUIRE(document);
            auto parameter = session.score.parameters.front();
            parameter.maximum = 0.75F;
            CHECK(document->Apply(instance, 12, parameter) == Status::InvalidRule);
            auto rule = session.score.rules.back();
            rule.conditions.resize(MaximumAdaptiveMusicParameters + 1);
            CHECK(document->Apply(instance, 12, rule) == Status::LimitExceeded);
            CHECK(document->Apply(instance, 12, AdaptiveMusicState{}) == Status::InvalidRequest);
            for (std::uint64_t revision = 12; revision < 77; ++revision) {
                const auto segment = revision % 2 ? session.opening : session.loop;
                REQUIRE(document->Apply(instance, revision, AdaptiveMusicState{session.calm, segment}) == Status::Valid);
            }
            for (std::uint64_t revision = 77; revision < 141; ++revision)
                REQUIRE(document->Undo(instance, revision) == Status::Valid);
            CHECK(document->Undo(instance, 141) == Status::InvalidRequest);
            session.score.revision = std::numeric_limits<std::uint64_t>::max();
            document = AdaptiveMusicDocument::Open(session.identity, session.score);
            REQUIRE(document);
            CHECK(document->Apply(instance, session.score.revision, session.score.rules.front()) == Status::LimitExceeded);
        }
    }  // namespace
}  // namespace Horo::Editor
