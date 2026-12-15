#pragma once

/** @file AudioFrontendTestFixture.h
 * @brief Shared production Null output and lifetime guards for frontend contract tests.
 */
#include "AudioVoiceRenderTestFixture.h"
#include "Horo/Audio/Internal/AudioFrontendComposition.h"

#include <algorithm>
#include <utility>

namespace Horo::Tests::VoiceRenderFixture {
    namespace {
        /** @brief Records actual selected Null output while delegating every lifecycle rule to the production peer. */
        class CapturingOutput final : public Audio::Backend::AudioBackend {
        public:
            std::unique_ptr<Audio::Backend::NullAudioBackend> null =
                std::move(Audio::Backend::CreateNullAudioBackend({MixerFixture::Owner, 1, 1, 1}).Value());
            std::array<float, 16> left{};
            std::array<float, 16> right{};
            Audio::Backend::RenderPort port;
            AudioBackendKind reportedKind{AudioBackendKind::NullAudio}; /**< Permits non-Null estimate protocol tests. */
            AudioDurationObservation openedPlaybackLatency;
            std::optional<Audio::Backend::PlaybackLatencyEstimate> playbackLatency;
            std::optional<Audio::Backend::Event> delayedDeviceFact;
            bool primingSilent{};
            bool quiescingSilent{};
            bool rejectOpenedFormat{};
            bool foreignOpenedClock{};
            bool estimateAdapterLatency{};
            std::size_t callbackEntries{};
            std::uint64_t lastCallbackStart{};

            AudioBackendKind Kind() const noexcept override {
                return reportedKind;
            }

            AudioRuntimeId Owner() const noexcept override {
                return null->Owner();
            }

            Result<Audio::Backend::OperationId> Begin(const Audio::Backend::Request &request,
                                                      const AudioMonotonicTimestamp &deadline) override {
                if (const auto *start = std::get_if<Audio::Backend::Start>(&request)) {
                    port = start->render;
                    return null->Begin(Audio::Backend::Start{start->epoch, {this, Process}}, deadline);
                }
                return null->Begin(request, deadline);
            }

            Result<void> CommitRendering(const AudioDeviceEpoch &epoch) override {
                return null->CommitRendering(epoch);
            }

            std::optional<Audio::Backend::PlaybackLatencyEstimate> ReadPlaybackLatency(const AudioDeviceEpoch &) noexcept override {
                return playbackLatency;
            }

            Result<Audio::Backend::CancelDisposition> Cancel(const Audio::Backend::OperationId &operation) override {
                return null->Cancel(operation);
            }

            Result<std::optional<Audio::Backend::Completion>> Poll(const Audio::Backend::OperationId &operation) override {
                auto completion = null->Poll(operation);
                if (completion.HasError() ||
                    (!rejectOpenedFormat && !foreignOpenedClock && !estimateAdapterLatency && reportedKind == AudioBackendKind::NullAudio))
                    return completion;
                auto captured = std::move(completion).Value();
                if (captured.has_value())
                    if (auto *opened = std::get_if<Audio::Backend::Opened>(&captured->outcome)) {
                        if (rejectOpenedFormat)
                            opened->format.callbackFrames = 32;
                        if (foreignOpenedClock)
                            ++opened->timing.capturedAt.clockDomain;
                        if (estimateAdapterLatency)
                            opened->timing.adapterLatency = {AudioObservationQuality::Estimated, AudioObservationSource::Adapter, 1000,
                                                             opened->timing.capturedAt};
                        if (reportedKind != AudioBackendKind::NullAudio)
                            opened->timing.endToEndLatency = openedPlaybackLatency;
                    }
                return Result<std::optional<Audio::Backend::Completion>>::Success(std::move(captured));
            }

            Result<void> AcknowledgeCompletion(const Audio::Backend::OperationId &operation) override {
                return null->AcknowledgeCompletion(operation);
            }

            std::size_t DrainEvents(const std::span<Audio::Backend::Event> events) noexcept override {
                if (!delayedDeviceFact || events.empty())
                    return null->DrainEvents(events);
                events.front() = *std::exchange(delayedDeviceFact, std::nullopt);
                return 1 + null->DrainEvents(events.subspan(1));
            }

            Audio::Backend::AudioCallbackViolationDrain DrainSafetyViolations(
                const std::span<Audio::Backend::AudioCallbackViolation> records) noexcept override {
                return null->DrainSafetyViolations(records);
            }

            static Audio::Backend::RenderResult Process(void *context, const Audio::Backend::RenderInvocation &invocation) noexcept {
                auto &self = *static_cast<CapturingOutput *>(context);
                ++self.callbackEntries;
                self.lastCallbackStart = invocation.startedAt.nanoseconds;
                const auto rendered = self.port.process(self.port.context, invocation);
                bool silent = true;
                self.left.fill(0.0F);
                self.right.fill(0.0F);
                const auto frames = std::min(self.left.size(), static_cast<std::size_t>(invocation.output.validFrames));
                for (std::size_t index = 0; index < frames; ++index) {
                    self.left[index] = invocation.output.planes[0][index];
                    if (invocation.output.planes.size() > 1)
                        self.right[index] = invocation.output.planes[1][index];
                    silent = silent && self.left[index] == 0.0F && self.right[index] == 0.0F;
                }
                if (invocation.phase == Audio::Backend::RenderPhase::Priming)
                    self.primingSilent = silent;
                if (invocation.phase == Audio::Backend::RenderPhase::Quiescing)
                    self.quiescingSilent = silent;
                return rendered;
            }
        };

        /** @brief Exact discovery facts belong to explicit host composition, not the editor document. */
        Internal::AudioFrontendOutput Output(std::unique_ptr<CapturingOutput> backend, const std::uint32_t period = 16,
                                             const AudioLatencyProfile profile = AudioLatencyProfile::Balanced,
                                             const std::uint64_t formatRevision = 1) {
            const AudioDeviceEpoch epoch{{MixerFixture::Owner, 1, 1}, formatRevision, Scope.epoch};
            const auto kind = backend->Kind();
            const auto deviceClass = kind == AudioBackendKind::NullAudio ? AudioDeviceClass::Headless : AudioDeviceClass::Virtual;
            AudioDeviceSnapshot devices{.owner = MixerFixture::Owner,
                                        .backend = kind,
                                        .revision = 1,
                                        .devices = {{epoch.device, "Preview Fixture", deviceClass}},
                                        .defaults = {epoch.device, epoch.device, epoch.device}};
            Audio::Backend::Open open{epoch,
                                      {epoch.device, {48'000, MixerFixture::Profile().outputLayout}, {}, {period, period, period}},
                                      Audio::Backend::AccessMode::Shared,
                                      profile};
            return {std::move(backend), std::move(open), std::move(devices), 1};
        }

        /** @brief Completes exact Open/Start/Ready progression for a host-owned preview or document. */
        template <typename Owner> void CompleteOutputStart(Owner &owner, CapturingOutput &output) {
            REQUIRE(output.null->AdvanceControl().HasValue());
            REQUIRE(owner.Pump({1, 1'000'000'000}).HasValue());
            REQUIRE(output.null->AdvanceControl().HasValue());
            REQUIRE(owner.Pump({1, 1'000'000'000}).HasValue());
            REQUIRE(output.null->AdvanceCallback().HasValue());
            REQUIRE(owner.Pump({1, 1'000'000'000}).HasValue());
        }

        /** @brief Keeps production PCM preparation and all callback/storage owners in normal dependency order. */
        struct PreviewRig final {
            std::shared_ptr<AudioVoiceStateMachine> registry = Registry();
            Audio::PlaybackTest::SampleBuffers samples;
            CapturingOutput *output{};
            std::unique_ptr<AudioFrontend> frontend;

            struct ResidentSource {
                void (*initialize)(std::span<float>){};
                std::uint32_t rampFrames{1};
            };

            explicit PreviewRig(const std::uint32_t period = 16, const AudioLatencyProfile profile = AudioLatencyProfile::Balanced,
                                const std::uint64_t formatRevision = 1, const AudioBackendKind reportedKind = AudioBackendKind::NullAudio,
                                const std::optional<MixerMeterTap> meter = std::nullopt, const AudioCinematicClip *clip = nullptr,
                                ResidentSource source = {nullptr, 1}) {
                auto backend = std::make_unique<CapturingOutput>();
                output = backend.get();
                output->reportedKind = reportedKind;
                auto candidate = Output(std::move(backend), period, profile, formatRevision);
                auto playback = Playback();
                playback.rampFrames = source.rampFrames;
                if (source.initialize)
                    source.initialize(samples.pcm);
                auto voice = AudioVoiceRenderRuntime::CreateResident(registry, samples.Source(), playback, Descriptor());
                REQUIRE(voice.HasValue());
                auto mixer = MixerFixture::Profile();
                mixer.meter = meter;
                Internal::AudioFrontendResources resources{Scope,
                                                           Staging(),
                                                           std::move(voice).Value(),
                                                           Runtime(mixer),
                                                           Plan(Asset(), 1, nullptr, mixer),
                                                           Request()};
                if (clip)
                    REQUIRE(Internal::AudioFrontendComposition::PrepareClip(resources, *clip).HasValue());
                auto created = Internal::AudioFrontendComposition::Create(resources, candidate);
                REQUIRE(created.HasValue());
                frontend = std::move(created).Value();
            }

            ~PreviewRig() {
                Retire();
            }

            void Retire() {
                if (!frontend)
                    return;
                frontend->Close();
                for (std::size_t step = 0; step < 16 && frontend->Snapshot().phase != AudioFrontendPhase::Closed; ++step) {
                    (void)frontend->Pump({1, output->lastCallbackStart + 1'000'000'000});
                    (void)output->null->AdvanceControl();
                    const auto phase = output->null->State();
                    if (phase == Audio::Backend::NullAudioBackendState::Priming ||
                        phase == Audio::Backend::NullAudioBackendState::Quiescing)
                        (void)output->null->AdvanceCallback();
                }
            }

            void Activate() {
                REQUIRE(frontend->Start({1, 1'000'000'000}).HasValue());
                REQUIRE(output->null->AdvanceControl().HasValue());
                REQUIRE(frontend->Pump({1, 1'000'000'000}).HasValue());
                REQUIRE(output->null->AdvanceControl().HasValue());
                REQUIRE(frontend->Pump({1, 1'000'000'000}).HasValue());
                CHECK(frontend->Snapshot().phase == AudioFrontendPhase::Starting);
                REQUIRE(output->null->AdvanceCallback().HasValue());
                REQUIRE(frontend->Pump({1, 1'000'000'000}).HasValue());
                REQUIRE(frontend->Snapshot().phase == AudioFrontendPhase::Active);
            }

            void Control(const AudioVoiceControl operation) {
                const auto admitted = frontend->Transport({frontend->Snapshot().voice, operation});
                REQUIRE(admitted.HasValue());
                REQUIRE(admitted.Value().status == AudioCommandStagingStatus::Ok);
                REQUIRE(frontend->Pump({1, 1'000'000'000}).HasValue());
                REQUIRE(output->null->AdvanceCallback().HasValue());
            }
        };

        /** @brief Completes asynchronous fixture teardown even when a fatal test assertion unwinds. */
        template <typename Owner, typename Phase> struct RetireOnExit final {
            Owner &owner;
            CapturingOutput &output;
            Phase closed;

            ~RetireOnExit() {
                owner.Close();
                for (std::size_t step = 0; step < 16 && owner.Snapshot().phase != closed; ++step) {
                    (void)owner.Pump({1, 1'000'000'000});
                    if (owner.Snapshot().phase == closed)
                        break;  // Document pumping may already have destroyed the output owner.
                    (void)output.null->AdvanceControl();
                    const auto phase = output.null->State();
                    if (phase == Audio::Backend::NullAudioBackendState::Priming ||
                        phase == Audio::Backend::NullAudioBackendState::Quiescing)
                        (void)output.null->AdvanceCallback();
                }
            }
        };

    }  // namespace
}  // namespace Horo::Tests::VoiceRenderFixture
