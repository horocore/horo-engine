#pragma once

#include "../../../apps/HoroEditor/app/ImmersiveCommandEnvelope.h"

#include <catch2/catch_test_macros.hpp>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

namespace Horo::Editor::Tests::ImmersiveSpeech {
    using Status = SpeechTranscriptionStatus;
    using Kind = SpeechHypothesisKind;
    namespace Capture = Audio::Backend;

    enum class SpeechOperation {
        Open,
        Append,
        FinishInput,
        Poll
    };

    /** @brief Records only operation counts and supplies controlled provider updates to the test session. */
    struct SpeechFixtureProvider final : ISpeechProvider {
        struct Stream final : ISpeechProviderStream {
            Stream(SpeechFixtureProvider &state, std::stop_token stop) : fixture(state), stop_(std::move(stop)) {}

            ~Stream() override {
                if (fixture.onClose)
                    fixture.onClose(stop_);
            }

            bool Append(const Capture::AudioCapturedBlock &, std::span<const Audio::AudioSample>, std::stop_token stop) noexcept override {
                ++fixture.blocks;
                fixture.WaitForStop(SpeechOperation::Append, stop);
                return fixture.available;
            }

            bool FinishInput(std::stop_token stop) noexcept override {
                ++fixture.finished;
                fixture.WaitForStop(SpeechOperation::FinishInput, stop);
                return fixture.available;
            }

            SpeechProviderPoll Poll(std::stop_token stop) noexcept override {
                ++fixture.polls;
                fixture.WaitForStop(SpeechOperation::Poll, stop);
                if (fixture.stopDuringPoll)
                    fixture.stopDuringPoll->request_stop();
                return fixture.next;
            }

            void Cancel() noexcept override {
                ++fixture.cancelled;
                fixture.stopRequestedAtCancel = stop_.stop_requested();
            }

            SpeechFixtureProvider &fixture;
            std::stop_token stop_;
        };

        std::unique_ptr<ISpeechProviderStream> Open(std::string_view locale, const Audio::AudioProcessingFormat &format,
                                                    std::stop_token stop) noexcept override {
            ++opens;
            admittedStop = stop;
            WaitForStop(SpeechOperation::Open, stop);
            CHECK(locale == "tr-TR");
            CHECK(format.sampleRate == 48'000);
            if (!available)
                return {};
            return std::make_unique<Stream>(*this, stop);
        }

        /** @brief Waits for the selected call to receive the session's cooperative stop signal. */
        void WaitForStop(SpeechOperation operation, std::stop_token stop) noexcept {
            if (operation != waitDuring)
                return;
            if (beforeWait)
                beforeWait();
            std::mutex mutex;
            std::condition_variable_any wake;
            std::unique_lock lock{mutex};
            wake.wait_for(lock, stop, std::chrono::seconds(2), [] {
                return false;
            });
            observedStop = stop.stop_requested();
        }

        std::stop_source *stopDuringPoll{};
        std::stop_token admittedStop;
        std::function<void()> beforeWait;
        std::function<void(std::stop_token)> onClose;
        std::optional<SpeechOperation> waitDuring;
        SpeechProviderPoll next;
        unsigned opens{};
        unsigned blocks{};
        unsigned finished{};
        unsigned polls{};
        unsigned cancelled{};
        bool available{true};
        bool observedStop{};
        bool stopRequestedAtCancel{};
    };

    /** @brief Owns one true authoring generation and one checked microphone source. */
    struct SpeechFixture final {
        ImmersiveAuthoringContext owner;
        const Capture::AudioCaptureBufferDescriptor source{.device = {Audio::AudioRuntimeId::Create(2).Value(), 3, 1},
                                                           .generation = 4,
                                                           .clockDomain = 5,
                                                           .format = {48'000,
                                                                      Audio::MakeAudioSpeakerLayout(Audio::AudioSpeakerPreset::Mono)},
                                                           .slots = 2,
                                                           .maximumFrames = 2,
                                                           .budgetBytes = 4096};
        std::stop_source stop;
        SpeechFixtureProvider provider;
        std::unique_ptr<ImmersiveSpeechTranscription> stream;
        ImmersiveAuthoringMode mode{ImmersiveAuthoringMode::Edit};
        std::optional<ImmersiveContextIdentity> workspaceIdentity;

        /** @brief Publishes a real context whose live owner can revoke it while the worker holds a copy. */
        ImmersivePlanningContext Context(const CancellationToken &lifetime = {}) {
            const XR::XRSessionId session{{XR::XRRuntimeGeneration::Create(1).Value(), {0, 1}}, {0, 1}};
            const ImmersiveContextIdentity identity{1,
                                                    1,
                                                    1,
                                                    session,
                                                    {session, {0, 1}},
                                                    1,
                                                    1,
                                                    1,
                                                    XR::XRCapabilityRevision::Create(1).Value(),
                                                    mode,
                                                    mode == ImmersiveAuthoringMode::Edit ? 0U : 7U,
                                                    true,
                                                    true};
            const auto context = owner.Publish(workspaceIdentity.value_or(identity), {}, lifetime);
            REQUIRE(context);
            return *context;
        }

        void Prepare() {
            auto prepared = ImmersiveSpeechTranscription::Prepare(owner, Context(), source, "tr-TR", 0.5F, stop.get_token());
            REQUIRE(prepared.status == Status::Accepted);
            REQUIRE(prepared.stream);
            stream = std::move(prepared.stream);
        }

        void StartWithAudio() {
            Prepare();
            REQUIRE(stream->Start(provider) == Status::Accepted);
            REQUIRE(stream->Append(source, FirstBlock(), Samples) == Status::Accepted);
        }

        /** @brief Returns the first sample at a nonzero point on the admitted clock. */
        static Capture::AudioCapturedBlock FirstBlock() {
            return {.start = {5, 1'000'000}, .sequence = 1, .frames = 2};
        }

        static constexpr std::array<Audio::AudioSample, 2> Samples{0.125F, -0.125F};
    };

    /** @brief Uses a tight provider window inside the admitted PCM. */
    inline SpeechHypothesisView Transcript(const Kind kind = Kind::Partial) {
        return {kind, {5, 1'000'000}, {5, 1'040'000}, 0.8F, "Seçili nesne"};
    }

    /** @brief Makes one owner-scoped XR observation with an independently measured audio-clock interval. */
    inline ImmersiveSpatialObservation SpatialObservation(const ImmersivePlanningContext &context, const std::uint64_t revision,
                                                          const std::uint64_t earliest, const std::uint64_t latest) {
        const auto session = context.Identity().xrSession;
        const auto origin = XR::XRWorldOriginRevision::Create(1).Value();
        return {{session, XR::XRTrackingSnapshotRevision::Create(revision).Value(), origin,
                 XR::XRRuntimeTime::Create(static_cast<std::int64_t>(revision) * 17).Value(), 2},
                {{session, {1, 2}},
                 XR::XRControllerInteractionPose::Aim,
                 {context.Identity().referenceSpace, XR::XRSpaceKind::World, origin},
                 XR::XRTrackingConfidence::High,
                 Math::Vec3{}},
                {5, earliest},
                {5, latest}};
    }

    /** @brief Produces final evidence from the actual provider and transcription lifecycle. */
    inline ImmersiveSpeechEvidence FinalEvidence(SpeechFixture &fixture) {
        fixture.StartWithAudio();
        REQUIRE(fixture.stream->FinishInput() == Status::Accepted);
        fixture.provider.next = Transcript(Kind::Final);
        auto result = fixture.stream->Poll();
        REQUIRE(result.status == Status::Finished);
        REQUIRE(result.evidence);
        return std::move(*result.evidence);
    }

    /** @brief Replays a single model intent with no transport, credentials or recorded voice. */
    struct ReplayModel final : Agent::IModelProvider {
        Agent::ModelToolIntent intent;
        std::size_t calls{};
        bool unavailable{};
        std::function<void()> beforeEvents;

        Agent::ProviderDiscovery Discover(std::stop_token) override {
            return {};
        }

        Agent::ModelOutcome Stream(const Agent::ModelRequest &, const Agent::ModelEventSink &sink, std::stop_token) override {
            ++calls;
            if (beforeEvents)
                beforeEvents();
            if (unavailable)
                return {Agent::ModelError{Agent::ModelErrorCode::Unavailable, "Replay provider unavailable", std::nullopt}};
            if (!sink({.kind = Agent::ModelEventKind::ToolIntent, .tool = intent}) || !sink({.kind = Agent::ModelEventKind::Completed}))
                return {Agent::ModelError{Agent::ModelErrorCode::Cancelled, "Replay stopped", std::nullopt}};
            return {};
        }
    };
}  // namespace Horo::Editor::Tests::ImmersiveSpeech
