#include "../../../apps/HoroEditor/app/MacOnDeviceSpeechProvider.h"
#include "../../../apps/HoroEditor/app/MacSpeechRecognitionState.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <thread>

namespace Horo::Editor {
    TEST_CASE("Mac speech validates every native segment before exposing transcript timing", "[agent][immersive][speech][macos]") {
        constexpr double Limit = 15.0;
        MacSpeechSegmentRange range;
        CHECK_FALSE(range.HasTiming());
        REQUIRE(range.Add(1.0, 0.0, Limit));
        CHECK_FALSE(range.HasTiming());
        REQUIRE(range.Add(1.0, 1.0, Limit));
        CHECK(range.HasTiming());
        SECTION("ordered segments may overlap or end at the input limit") {
            CHECK(range.Add(1.5, 1.0, Limit));
            CHECK(range.Add(14.0, 1.0, Limit));
            CHECK(range.Start() == 1.0);
            CHECK(range.End() == Limit);
        }
        SECTION("malformed intermediate segments cannot change the range") {
            CHECK_FALSE(range.Add(0.5, 2.0, Limit));
            CHECK_FALSE(range.Add(1.5, 0.25, Limit));
            CHECK_FALSE(range.Add(3.0, -0.5, Limit));
            CHECK_FALSE(range.Add(14.0, 2.0, Limit));
            CHECK_FALSE(range.Add(3.0, std::numeric_limits<double>::quiet_NaN(), Limit));
            CHECK_FALSE(range.Add(std::numeric_limits<double>::infinity(), 1.0, Limit));
            CHECK(range.Start() == 1.0);
            CHECK(range.End() == 2.0);
        }
    }

    TEST_CASE("Mac speech rejects a final callback before the input seal", "[agent][immersive][speech][macos]") {
        using enum MacSpeechRecognitionState::Callback;
        MacSpeechRecognitionState state;
        REQUIRE(state.AcceptsAudio());
        CHECK(state.Publish(false, false) == Keep);
        CHECK(state.Publish(true, false) == Clear);
        CHECK(state.Failed());
        CHECK_FALSE(state.AcceptsAudio());
        CHECK_FALSE(state.Seal());
        CHECK(state.Publish(true, false) == Ignore);
    }

    TEST_CASE("Mac speech retains one final callback after the input seal", "[agent][immersive][speech][macos]") {
        using enum MacSpeechRecognitionState::Callback;
        MacSpeechRecognitionState state;
        REQUIRE(state.Seal());
        CHECK_FALSE(state.AcceptsAudio());
        CHECK(state.Publish(false, false) == Keep);
        CHECK(state.Publish(true, false) == Keep);
        CHECK_FALSE(state.Failed());
        CHECK(state.Publish(false, true) == Ignore);
    }

    TEST_CASE("Mac speech clears pending recognition on failure or retirement", "[agent][immersive][speech][macos]") {
        using enum MacSpeechRecognitionState::Callback;
        MacSpeechRecognitionState state;
        CHECK(state.Publish(false, false) == Keep);
        REQUIRE(state.Seal());
        SECTION("native failure") {
            CHECK(state.Publish(false, true) == Clear);
            CHECK(state.Failed());
        }
        SECTION("native failure accompanied by a final result") {
            CHECK(state.Publish(true, true) == Clear);
            CHECK(state.Failed());
        }
        SECTION("worker retirement") {
            state.Close();
            CHECK_FALSE(state.Failed());
        }
        CHECK_FALSE(state.AcceptsAudio());
        CHECK(state.Publish(true, false) == Ignore);
    }

    TEST_CASE("Mac speech rechecks terminal callbacks before handing a converted result to the worker",
              "[agent][immersive][speech][macos]") {
        using enum MacSpeechRecognitionState::Callback;
        using Delivery = MacSpeechRecognitionState::Delivery;
        MacSpeechRecognitionState state;
        REQUIRE(state.Publish(false, false) == Keep);
        REQUIRE(state.Deliver(false) == Delivery::Ready);
        REQUIRE(state.Seal());
        SECTION("a native failure arrives during partial conversion") {
            REQUIRE(state.Publish(false, true) == Clear);
            CHECK(state.Deliver(false) == Delivery::Failed);
        }
        SECTION("the final result supersedes a partial during conversion") {
            REQUIRE(state.Publish(true, false) == Keep);
            CHECK(state.Deliver(false) == Delivery::Pending);
            CHECK(state.Deliver(true) == Delivery::Ready);
        }
        SECTION("retirement withdraws converted results") {
            state.Close();
            CHECK(state.Deliver(false) == Delivery::Pending);
            CHECK(state.Deliver(true) == Delivery::Pending);
        }
    }

    TEST_CASE("Mac speech does not start a recognizer in an unpackaged test executable", "[agent][immersive][speech][macos]") {
        REQUIRE(ObserveMacSpeechAuthorization() == MacSpeechAuthorization::Unavailable);
        CHECK(RequestMacSpeechAuthorization() == MacSpeechAuthorization::Unavailable);
        MacOnDeviceSpeechProvider provider;
        const Audio::AudioProcessingFormat format{48'000, Audio::MakeAudioSpeakerLayout(Audio::AudioSpeakerPreset::Mono)};
        CHECK_FALSE(provider.Open("en-US", format, {}));
    }

    TEST_CASE("Mac speech authorization requires the main thread", "[agent][immersive][speech][macos]") {
        MacSpeechAuthorization authorization{};
        std::jthread worker([&authorization] {
            authorization = RequestMacSpeechAuthorization();
        });
        worker.join();
        CHECK(authorization == MacSpeechAuthorization::Unavailable);
    }
}  // namespace Horo::Editor
