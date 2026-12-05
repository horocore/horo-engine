#include "../../../apps/HoroEditor/app/MacOnDeviceSpeechProvider.h"
#include "../../../apps/HoroEditor/app/MacSpeechRecognitionState.h"

#include <catch2/catch_test_macros.hpp>
#include <thread>

namespace Horo::Editor {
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
