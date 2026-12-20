#include "AudioFrontendTestFixture.h"
#include "Horo/Editor/AudioEditorDocument.h"

#include <atomic>
#include <thread>

namespace Horo::Tests::VoiceRenderFixture {
    namespace {
        Editor::DocumentIdentity Document() {
            return {{Editor::DocumentKind::Asset, Editor::SourceDocumentId::Parse("audio/preview.horoaudio").Value()},
                    Editor::DocumentInstanceId::Create(1).Value()};
        }

        TEST_CASE("Meter reads remain coherent while the callback replaces unread pages", "[audio][frontend][meter]") {
            const MixerMeterTap tap{IdOf<AudioBusId>(2), MixerSendTap::PostFader};
            PreviewRig rig(16, AudioLatencyProfile::Balanced, 1, AudioBackendKind::NullAudio, tap);
            rig.Activate();
            rig.Control(AudioVoiceControl::Start);
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
            std::atomic<bool> done{};
            bool rendered = true;
            constexpr unsigned Windows = 40;
            std::jthread callback([&] {
                for (unsigned block = 1; block < Windows * 300; ++block)
                    rendered &= rig.output->null->AdvanceCallback().HasValue();
                done.store(true);
            });
            bool coherent = true;
            std::uint64_t last{};
            MixerMeterReading reading;
            do {
                if (rig.frontend->ReadMixerMeter(Identity(1), reading)) {
                    coherent &= reading.tap == tap && reading.endFrame >= last && reading.endFrame % 4800 == 0;
                    coherent &= reading.samplePeak > 0 && reading.rms > 0;
                    last = reading.endFrame;
                }
                std::this_thread::yield();
            } while (!done.load());
            callback.join();
            CHECK(rendered);
            CHECK(coherent);
            REQUIRE(rig.frontend->ReadMixerMeter(Identity(1), reading));
            CHECK(reading.endFrame == Windows * 4800);
        }

        TEST_CASE("Frontend publishes only complete meter windows from the acknowledged graph", "[audio][frontend][meter]") {
            auto profile = MixerFixture::Profile();
            profile.meter = MixerMeterTap{IdOf<AudioBusId>(2), MixerSendTap::PostFader};
            PreviewRig rig(16, AudioLatencyProfile::Balanced, 1, AudioBackendKind::NullAudio, profile.meter);
            auto &frontend = *rig.frontend;
            MixerMeterReading reading;
            reading.endFrame = 17;
            CHECK_FALSE(frontend.ReadMixerMeter(Identity(0), reading));
            rig.Activate();
            rig.Control(AudioVoiceControl::Start);
            const auto pump = [&] {
                REQUIRE(frontend.Pump({1, 1'000'000'000}).HasValue());
            };
            const auto render = [&](const unsigned blocks) {
                bool ok = true;
                const auto allocations = AllocationProbe::Count();
                const auto frees = AllocationProbe::FreeCount();
                for (unsigned i = 0; i < blocks; ++i)
                    ok &= rig.output->null->AdvanceCallback().HasValue();
                const auto allocated = AllocationProbe::Count() - allocations;
                const auto released = AllocationProbe::FreeCount() - frees;
                REQUIRE(ok);
                CHECK(allocated == 0);
                CHECK(released == 0);
            };
            pump();
            render(298);
            CHECK_FALSE(frontend.ReadMixerMeter(Identity(1), reading));
            CHECK(reading.endFrame == 17);
            render(1);
            REQUIRE(frontend.ReadMixerMeter(Identity(1), reading));
            CHECK(reading.tap == *profile.meter);
            CHECK(reading.endFrame == 4800);
            CHECK(reading.samplePeak > 0);
            auto stale = Identity(1);
            ++stale.assetRevision;
            CHECK_FALSE(frontend.ReadMixerMeter(stale, reading));
            stale = Identity(1);
            ++stale.epoch;
            CHECK_FALSE(frontend.ReadMixerMeter(stale, reading));
            render(900);
            REQUIRE(frontend.ReadMixerMeter(Identity(1), reading));
            CHECK(reading.endFrame == 19200);
            CHECK(reading.momentaryLufs.has_value());

            auto asset = Asset();
            asset.buses[1].defaults.muted = true;
            auto next = Plan(asset, 2, nullptr, profile);
            REQUIRE(frontend.PublishMixerReload(next, Identity(2), 1, 0).status == AudioCommandStagingStatus::Ok);
            pump();
            render(299);
            CHECK_FALSE(frontend.ReadMixerMeter(Identity(1), reading));
            CHECK_FALSE(frontend.ReadMixerMeter(Identity(2), reading));
            pump();
            CHECK_FALSE(frontend.ReadMixerMeter(Identity(2), reading));
            CHECK(reading.endFrame == 19200);
            render(1);
            REQUIRE(frontend.ReadMixerMeter(Identity(2), reading));
            CHECK(reading.endFrame == 4800);
            CHECK(reading.samplePeak == 0);
            CHECK_FALSE(reading.momentaryLufs.has_value());
            CHECK_FALSE(frontend.ReadMixerMeter(Identity(1), reading));
            frontend.Close();
            CHECK_FALSE(frontend.ReadMixerMeter(Identity(2), reading));
        }

        TEST_CASE("Frontend gain and mute edits follow the playing voice only after a compatible staged swap", "[audio][frontend][mixer]") {
            using enum AudioCommandStagingStatus;
            PreviewRig rig;
            auto asset = Asset();
            asset.buses[1].defaults.gainDb = -6.0206F;
            auto gain = Plan(asset, 2);
            auto &frontend = *rig.frontend;
            CHECK(frontend.PublishMixerReload(gain, Identity(2), 1, 4).status == Inactive);
            rig.Activate();
            CHECK(frontend.Snapshot().mixerGeneration == 0);
            rig.Control(AudioVoiceControl::Start);
            const auto full = rig.output->left[8];
            REQUIRE(full > 0);
            const auto pump = [&] {
                REQUIRE(frontend.Pump({1, 1'000'000'000}).HasValue());
            };
            pump();
            const auto voice = frontend.Snapshot().voice;
            REQUIRE(frontend.Snapshot().mixerGeneration == 1);
            REQUIRE(frontend.PublishMixerReload(gain, Identity(2), 1, 4).status == Ok);
            REQUIRE_FALSE(gain);
            REQUIRE(rig.output->null->AdvanceCallback().HasValue());
            CHECK(rig.output->left[8] == full);
            asset.buses[1].defaults.muted = true;
            auto mute = Plan(asset, 3);
            pump();
            REQUIRE(frontend.PublishMixerReload(mute, Identity(3), 2, 4).status == Busy);
            REQUIRE(mute);
            CHECK(frontend.Snapshot().mixerGeneration == 1);
            const auto allocations = AllocationProbe::Count();
            const auto frees = AllocationProbe::FreeCount();
            const auto rendered = rig.output->null->AdvanceCallback();
            const auto allocated = AllocationProbe::Count() - allocations;
            const auto released = AllocationProbe::FreeCount() - frees;
            REQUIRE(rendered.HasValue());
            CHECK(allocated == 0);
            CHECK(released == 0);
            CHECK(std::abs(rig.output->left[8] - 0.5F * full) < 2e-6F);
            CHECK(frontend.Snapshot().mixerGeneration == 1);
            pump();
            CHECK(frontend.Snapshot().mixerGeneration == 2);
            CHECK(frontend.PublishMixerReload(mute, Identity(3), 1, 4).status == InvalidCommand);
            CHECK(frontend.PublishMixerReload(mute, Identity(4), 2, 4).status == InvalidCommand);
            REQUIRE(mute);
            REQUIRE(rig.output->null->AdvanceCallback().HasValue());
            CHECK(std::abs(rig.output->left[8] - 0.5F * full) < 2e-6F);
            REQUIRE(frontend.PublishMixerReload(mute, Identity(3), 2, 4).status == Ok);
            pump();
            REQUIRE(rig.output->null->AdvanceCallback().HasValue());
            CHECK(rig.output->left[0] > 0);
            CHECK(rig.output->left[8] == 0);
            pump();
            CHECK(frontend.Snapshot().mixerGeneration == 3);
            CHECK(frontend.Snapshot().voice == voice);
            MixerFixture::Probe probe;
            MixerFixture::Factory factory(probe);
            auto incompatible = Plan(Asset(true), 4, &factory);
            CHECK(frontend.PublishMixerReload(incompatible, Identity(4), 3, 4).status == InvalidCommand);
            frontend.Close();
            CHECK(frontend.PublishMixerReload(incompatible, Identity(4), 3, 4).status == Inactive);
            CHECK(frontend.Snapshot().mixerGeneration == 0);
            CHECK(incompatible);
        }

        TEST_CASE("AudioFrontend closes partial startup without activating a hidden replacement", "[audio][frontend][rollback]") {
            PreviewRig rig;
            SECTION("never opened") {
                CHECK(rig.frontend->Start({2, 1'000'000'000}).HasError());
                CHECK(rig.output->null->State() == Audio::Backend::NullAudioBackendState::Closed);
                rig.frontend->Close();
                const auto retired = rig.frontend->Pump({1, 1'000'000'000});
                REQUIRE(retired.HasError());
                CHECK(retired.ErrorValue().code.Value() == AudioErrors::IdentityInvalid.code.Value());
                REQUIRE(rig.frontend->Snapshot().failure.has_value());
                CHECK(rig.frontend->Snapshot().failure->code.Value() == AudioErrors::IdentityInvalid.code.Value());
            }
            SECTION("open is still pending") {
                REQUIRE(rig.frontend->Start({1, 1'000'000'000}).HasValue());
                rig.frontend->Close();
                REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
                CHECK(rig.frontend->Snapshot().phase == AudioFrontendPhase::Closing);
                REQUIRE(rig.output->null->AdvanceControl().HasValue());
                REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
                REQUIRE(rig.output->null->AdvanceControl().HasValue());
                REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
                CHECK_FALSE(rig.output->primingSilent);  // No callback or voice was ever started.
            }
            SECTION("start is still pending") {
                REQUIRE(rig.frontend->Start({1, 1'000'000'000}).HasValue());
                REQUIRE(rig.output->null->AdvanceControl().HasValue());
                REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
                rig.frontend->Close();
                REQUIRE(rig.output->null->AdvanceControl().HasValue());
                REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
                REQUIRE(rig.output->null->AdvanceCallback().HasValue());
                REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
                REQUIRE(rig.output->null->AdvanceControl().HasValue());
                REQUIRE(rig.output->null->AdvanceCallback().HasValue());
                REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
                REQUIRE(rig.output->null->AdvanceControl().HasValue());
                REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
                REQUIRE(rig.output->null->AdvanceControl().HasValue());
                REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
                CHECK(rig.output->primingSilent);
                CHECK(rig.output->quiescingSilent);
            }
            CHECK(rig.frontend->Snapshot().phase == AudioFrontendPhase::Closed);
            CHECK(rig.output->null->State() == Audio::Backend::NullAudioBackendState::Closed);
            CHECK(rig.registry->Snapshot(rig.frontend->Snapshot().voice).HasError());
            CHECK(rig.frontend->Snapshot().pendingOperations == 0);
            CHECK(rig.frontend->Snapshot().retainedOperationResults == 0);
        }

        TEST_CASE("AudioFrontend retains negotiation failure through output retirement", "[audio][frontend][rollback]") {
            PreviewRig rig;
            SECTION("unadmitted block size") {
                rig.output->rejectOpenedFormat = true;
            }
            SECTION("foreign observation clock") {
                rig.output->foreignOpenedClock = true;
            }
            REQUIRE(rig.frontend->Start({1, 1'000'000'000}).HasValue());
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasError());
            CHECK(rig.frontend->Snapshot().phase == AudioFrontendPhase::Closing);
            CHECK_FALSE(rig.frontend->Snapshot().outputTiming.opened.has_value());
            CHECK_FALSE(rig.output->primingSilent);
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasError());
            CHECK(rig.frontend->Snapshot().phase == AudioFrontendPhase::Closed);
            CHECK(rig.frontend->Snapshot().failure.has_value());
            CHECK(rig.output->null->State() == Audio::Backend::NullAudioBackendState::Closed);
        }

        TEST_CASE("AudioFrontend publishes distinct requested negotiated and estimated latency facts for each output",
                  "[audio][frontend][timing]") {
            PreviewRig stable;
            stable.output->estimateAdapterLatency = true;
            const auto prepared = stable.frontend->Snapshot().outputTiming;
            CHECK(prepared.requestedProfile == AudioLatencyProfile::Balanced);
            CHECK(prepared.requestedSampleRate == 48'000);
            CHECK(prepared.requestedPeriod.preferredFrames == 16);
            CHECK_FALSE(prepared.opened.has_value());
            stable.Activate();
            const auto configured = stable.frontend->Snapshot().outputTiming;
            REQUIRE(configured.opened.has_value());
            CHECK(configured.opened->processingCallbackFrames == 16);
            CHECK(configured.opened->processingSampleRate == 48'000);
            CHECK(configured.opened->observations.epoch.formatRevision == 1);
            CHECK(configured.opened->observations.adapterLatency.quality == AudioObservationQuality::Estimated);
            CHECK(configured.opened->observations.adapterLatency.source == AudioObservationSource::Adapter);
            CHECK(configured.opened->observations.adapterLatency.nanoseconds == 1000);
            CHECK_FALSE(configured.opened->nativePeriodFrames.has_value());
            CHECK(configured.opened->observations.hardwareLatency.quality == AudioObservationQuality::Unsupported);
            CHECK(configured.opened->observations.endToEndLatency.quality == AudioObservationQuality::Unsupported);
            CHECK(configured.mixerDspLatency.frames == 0);
            CHECK(configured.mixerDspLatency.sampleRate == 48'000);
            CHECK(configured.resamplerLookAhead.frames == Playback().plan.Requirements().maximumLookAheadFrames);
            CHECK(configured.resamplerLookAhead.sampleRate == Playback().plan.Descriptor().inputRate);
            CHECK_FALSE(configured.decodedQueueDepth.has_value());
            stable.Retire();
            REQUIRE(stable.frontend->Snapshot().phase == AudioFrontendPhase::Closed);
            CHECK_FALSE(stable.frontend->Snapshot().outputTiming.opened.has_value());

            PreviewRig interactive{8, AudioLatencyProfile::Interactive, 2};
            interactive.Activate();
            const auto replaced = interactive.frontend->Snapshot().outputTiming;
            REQUIRE(replaced.opened.has_value());
            CHECK(replaced.requestedProfile == AudioLatencyProfile::Interactive);
            CHECK(replaced.requestedPeriod.preferredFrames == 8);
            CHECK(replaced.opened->processingCallbackFrames == 8);
            CHECK(replaced.opened->observations.epoch.formatRevision == 2);
            CHECK(replaced.opened->observations.adapterLatency.quality == AudioObservationQuality::Unknown);
            CHECK_FALSE(replaced.opened->observations.adapterLatency.nanoseconds.has_value());
            CHECK(configured.opened->observations.epoch.formatRevision == 1);
        }

        TEST_CASE("AudioFrontend accepts playback estimates only for the current committed epoch and clock", "[audio][frontend][timing]") {
            constexpr AudioMonotonicTimestamp deadline{1, 1'000'000'000};
            PreviewRig rig{16, AudioLatencyProfile::Balanced, 1, AudioBackendKind::SDL3Audio};
            rig.Activate();
            const auto current = rig.frontend->Snapshot();
            REQUIRE(current.outputTiming.opened.has_value());
            CHECK(current.outputTiming.opened->observations.endToEndLatency.quality == AudioObservationQuality::Unknown);
            const AudioMonotonicTimestamp observed{deadline.clockDomain,
                                                   current.outputTiming.opened->observations.capturedAt.nanoseconds + 1};
            const Audio::Backend::PlaybackLatencyEstimate estimate{current.device,
                                                                   {AudioObservationQuality::Estimated, AudioObservationSource::BackendApi,
                                                                    2000, observed}};
            auto invalid = estimate;
            ++invalid.epoch.formatRevision;
            rig.output->playbackLatency = invalid;
            REQUIRE(rig.frontend->Pump(deadline).HasValue());
            CHECK(rig.frontend->Snapshot().outputTiming.opened->observations.endToEndLatency.quality == AudioObservationQuality::Unknown);
            invalid = estimate;
            ++invalid.latency.observedAt->clockDomain;
            rig.output->playbackLatency = invalid;
            REQUIRE(rig.frontend->Pump(deadline).HasValue());
            CHECK(rig.frontend->Snapshot().outputTiming.opened->observations.endToEndLatency.quality == AudioObservationQuality::Unknown);
            rig.output->playbackLatency = estimate;
            REQUIRE(rig.frontend->Pump(deadline).HasValue());
            const auto report = rig.frontend->Snapshot().outputTiming.opened->observations;
            CHECK(report.endToEndLatency.quality == AudioObservationQuality::Estimated);
            CHECK(report.endToEndLatency.source == AudioObservationSource::BackendApi);
            CHECK(report.endToEndLatency.nanoseconds == 2000);
            CHECK(report.hardwareLatency.quality == AudioObservationQuality::Unsupported);
            CHECK(report.capturedAt.nanoseconds == observed.nanoseconds);
        }

        TEST_CASE("AudioFrontend refreshes live estimates without relabeling or backdating evidence", "[audio][frontend][timing]") {
            constexpr AudioMonotonicTimestamp deadline{1, 1'000'000'000};
            PreviewRig rig{8, AudioLatencyProfile::Interactive, 2, AudioBackendKind::SDL3Audio};
            SECTION("timing starts unknown") {
                rig.output->openedPlaybackLatency.quality = AudioObservationQuality::Unknown;
            }
            SECTION("timing is temporarily unavailable at open") {
                rig.output->openedPlaybackLatency.quality = AudioObservationQuality::Unavailable;
            }
            rig.Activate();
            const auto epoch = rig.frontend->Snapshot().device;
            Audio::Backend::PlaybackLatencyEstimate estimate{epoch,
                                                             {AudioObservationQuality::Estimated, AudioObservationSource::BackendApi, 2'000,
                                                              AudioMonotonicTimestamp{1, 10}}};
            rig.output->playbackLatency = estimate;
            REQUIRE(rig.frontend->Pump(deadline).HasValue());
            const auto initial = rig.frontend->Snapshot().outputTiming.opened->observations;
            REQUIRE(initial.endToEndLatency.nanoseconds == 2'000);
            estimate.latency.nanoseconds = 0;
            estimate.latency.observedAt->nanoseconds = 20;
            rig.output->playbackLatency = estimate;
            REQUIRE(rig.frontend->Pump(deadline).HasValue());
            const auto refreshed = rig.frontend->Snapshot().outputTiming.opened->observations;
            CHECK(refreshed.endToEndLatency.nanoseconds == 0);
            CHECK(refreshed.endToEndLatency.quality == AudioObservationQuality::Estimated);
            CHECK(refreshed.endToEndLatency.source == AudioObservationSource::BackendApi);
            CHECK(refreshed.capturedAt.nanoseconds == 20);
            CHECK(refreshed.hardwareLatency.quality == AudioObservationQuality::Unsupported);
            CHECK_FALSE(refreshed.hardwareLatency.nanoseconds.has_value());
            CHECK(initial.endToEndLatency.nanoseconds == 2'000);
            CHECK(ValidateAudioDeviceTimingReport(refreshed, epoch, AudioBackendKind::SDL3Audio));

            estimate.latency.nanoseconds = 7'000;
            for (const auto time : {20U, 19U}) {
                estimate.latency.observedAt->nanoseconds = time;
                rig.output->playbackLatency = estimate;
                REQUIRE(rig.frontend->Pump(deadline).HasValue());
                CHECK(rig.frontend->Snapshot().outputTiming.opened->observations.endToEndLatency.nanoseconds == 0);
            }
            estimate.latency.observedAt->nanoseconds = 30;
            estimate.latency.quality = AudioObservationQuality::Reported;
            rig.output->playbackLatency = estimate;
            REQUIRE(rig.frontend->Pump(deadline).HasValue());
            rig.output->playbackLatency.reset();
            REQUIRE(rig.frontend->Pump(deadline).HasValue());
            const auto retained = rig.frontend->Snapshot().outputTiming.opened->observations;
            CHECK(retained.endToEndLatency.nanoseconds == 0);
            CHECK(retained.capturedAt.nanoseconds == 20);
            rig.frontend->Close();
            CHECK_FALSE(rig.frontend->Snapshot().outputTiming.opened.has_value());
        }

        TEST_CASE("AudioFrontend protects existing output evidence from backend estimates", "[audio][frontend][timing]") {
            using enum AudioObservationQuality;
            PreviewRig rig{16, AudioLatencyProfile::Balanced, 1, AudioBackendKind::SDL3Audio};
            auto &opened = rig.output->openedPlaybackLatency;
            SECTION("reported hardware API value") {
                opened = {Reported, AudioObservationSource::BackendApi, 4'000, AudioMonotonicTimestamp{1, 0}};
            }
            SECTION("adapter estimate") {
                opened = {Estimated, AudioObservationSource::Adapter, 5'000, AudioMonotonicTimestamp{1, 0}};
            }
            SECTION("unsupported physical latency") {
                opened.quality = Unsupported;
            }
            rig.Activate();
            rig.output->playbackLatency = Audio::Backend::PlaybackLatencyEstimate{rig.frontend->Snapshot().device,
                                                                                  {Estimated, AudioObservationSource::BackendApi, 3'000,
                                                                                   AudioMonotonicTimestamp{1, 10}}};
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
            const auto report = rig.frontend->Snapshot().outputTiming.opened->observations;
            CHECK(report.endToEndLatency.quality == opened.quality);
            CHECK(report.endToEndLatency.source == opened.source);
            CHECK(report.endToEndLatency.nanoseconds == opened.nanoseconds);
            CHECK(report.capturedAt.nanoseconds == 0);
        }

        TEST_CASE("AudioFrontend preserves callback allocation safety and explicit transport retry", "[audio][frontend][realtime-safety]") {
            PreviewRig rig;
            rig.Activate();
            auto foreign = rig.frontend->Snapshot().voice;
            ++foreign.generation;
            CHECK(rig.frontend->Transport({foreign, AudioVoiceControl::Start}).HasError());
            rig.Control(AudioVoiceControl::Start);
            for (std::size_t count = 0; count < 3; ++count)
                REQUIRE(rig.frontend->Transport({rig.frontend->Snapshot().voice, AudioVoiceControl::Pause}).Value().status ==
                        AudioCommandStagingStatus::Ok);
            CHECK(rig.frontend->Transport({rig.frontend->Snapshot().voice, AudioVoiceControl::Pause}).Value().status ==
                  AudioCommandStagingStatus::OrdinaryFull);
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
            const auto allocations = AllocationProbe::Count();
            const auto frees = AllocationProbe::FreeCount();
            const auto rendered = rig.output->null->AdvanceCallback();
            const auto allocationEnd = AllocationProbe::Count();
            const auto freeEnd = AllocationProbe::FreeCount();
            REQUIRE(rendered.HasValue());
            CHECK(allocationEnd == allocations);
            CHECK(freeEnd == frees);
            std::array<AudioFrontendOperationResult, 4> results;
            REQUIRE(rig.frontend->DrainTransportResults(results) == 4);
            CHECK(results[0].disposition == AudioFrontendOperationDisposition::Applied);
            CHECK(results[1].disposition == AudioFrontendOperationDisposition::Applied);
            CHECK(results[2].disposition == AudioFrontendOperationDisposition::Rejected);
            CHECK(results[3].disposition == AudioFrontendOperationDisposition::Rejected);
            CHECK(results[2].error != nullptr);
            CHECK(results[2].acceptedSequence != results[3].acceptedSequence);
        }

        TEST_CASE("AudioFrontend ignores device transition facts from an older output epoch", "[audio][frontend][device]") {
            PreviewRig rig{16, AudioLatencyProfile::Balanced, 2};
            rig.Activate();
            const auto selected = rig.frontend->Snapshot().device;
            auto previous = selected;
            --previous.formatRevision;
            using namespace Audio::Backend;
            SECTION("late service-loss reporting") {
                rig.output->delayedDeviceFact = Event{selected.device.owner, DeviceLost{previous, DeviceLossCause::ServiceRestart}};
            }
            SECTION("late interruption reporting") {
                rig.output->delayedDeviceFact = Event{selected.device.owner, DeviceInterruption{previous, InterruptionState::Began}};
            }
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
            CHECK(rig.frontend->Snapshot().phase == AudioFrontendPhase::Active);
            CHECK_FALSE(rig.frontend->Snapshot().failure.has_value());
            REQUIRE(rig.output->null->InjectDeviceLoss(DeviceLossCause::Disconnected).HasValue());
            const auto lost = rig.frontend->Pump({1, 1'000'000'000});
            REQUIRE(lost.HasError());
            CHECK(lost.ErrorValue().code.Value() == AudioErrors::DeviceLost.code.Value());
        }

        TEST_CASE("AudioFrontend retires a lost attached epoch before any ready or rendering callback", "[audio][frontend][device]") {
            using Audio::Backend::DeviceLossCause;
            using Audio::Backend::NullAudioBackendState;
            constexpr AudioMonotonicTimestamp deadline{1, 1'000'000'000};
            PreviewRig rig;
            REQUIRE(rig.frontend->Start(deadline).HasValue());
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            REQUIRE(rig.frontend->Pump(deadline).HasValue());
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            REQUIRE(rig.frontend->Pump(deadline).HasValue());
            REQUIRE(rig.output->null->State() == NullAudioBackendState::Priming);
            REQUIRE(rig.output->null->InjectDeviceLoss(DeviceLossCause::Disconnected).HasValue());
            const auto loss = rig.frontend->Pump(deadline);
            REQUIRE(loss.HasError());
            CHECK(loss.ErrorValue().code.Value() == AudioErrors::DeviceLost.code.Value());
            CHECK(rig.frontend->Snapshot().phase == AudioFrontendPhase::Closing);
            CHECK(rig.output->callbackEntries == 0);
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            REQUIRE(rig.output->null->State() == NullAudioBackendState::Quiescing);
            REQUIRE(rig.output->null->AdvanceCallback().HasValue());
            CHECK(rig.output->quiescingSilent);
            CHECK_FALSE(rig.output->primingSilent);
            rig.Retire();
            CHECK(rig.frontend->Snapshot().phase == AudioFrontendPhase::Closed);
            CHECK(rig.output->null->State() == NullAudioBackendState::Closed);
            CHECK(rig.output->callbackEntries == 1);
        }

        TEST_CASE("AudioFrontend retains terminal results until consumer acknowledgement", "[audio][frontend][backpressure]") {
            PreviewRig rig;
            rig.Activate();
            rig.Control(AudioVoiceControl::Start);
            std::array<AudioFrontendOperationResult, 1> result;
            REQUIRE(rig.frontend->DrainTransportResults(result) == 1);
            for (std::size_t index = 0; index < MaximumAudioFrontendOperations; ++index)
                rig.Control(index % 2 == 0 ? AudioVoiceControl::Pause : AudioVoiceControl::Resume);
            CHECK(rig.frontend->Snapshot().pendingOperations == 0);
            CHECK(rig.frontend->Snapshot().retainedOperationResults == MaximumAudioFrontendOperations);
            const auto rejected = rig.frontend->Transport({rig.frontend->Snapshot().voice, AudioVoiceControl::Pause});
            REQUIRE(rejected.HasValue());
            CHECK(rejected.Value().status == AudioCommandStagingStatus::Busy);
            CHECK(rejected.Value().sequence == 0);
            REQUIRE(rig.frontend->DrainTransportResults(result) == 1);
            CHECK(result[0].disposition == AudioFrontendOperationDisposition::Applied);
            rig.Control(AudioVoiceControl::Pause);
            CHECK(rig.frontend->Snapshot().retainedOperationResults == MaximumAudioFrontendOperations);
        }

        TEST_CASE("Audio document validates identity and fences independent authoring revisions", "[editor][audio][document]") {
            CHECK(Editor::AudioEditorDocument::Open({}, 1).HasError());
            CHECK(Editor::AudioEditorDocument::Open(Document(), 0).HasError());
            auto opened = Editor::AudioEditorDocument::Open(Document(), 3);
            REQUIRE(opened.HasValue());
            auto document = std::move(opened).Value();
            CHECK(document.Reload(2, 4).HasError());
            CHECK(document.Reload(3, 3).HasError());
            REQUIRE(document.SetFocused(3, true).HasValue());
            REQUIRE(document.Reload(3, 4).HasValue());
            CHECK(document.Snapshot().sourceRevision == 4);
            CHECK(document.Snapshot().identity == Document());
            CHECK(document.StartPreview(3, {1, 1'000'000'000}).HasError());
            CHECK(document.StartPreview(4, {1, 1'000'000'000}).HasError());
            auto moved = std::move(document);
            CHECK(document.Snapshot().phase == Editor::AudioEditorDocumentPhase::Closed);
            CHECK(moved.Snapshot().sourceRevision == 4);
            moved.Close();
            CHECK(moved.Snapshot().phase == Editor::AudioEditorDocumentPhase::Closed);
            CHECK(moved.Reload(4, 5).HasError());
        }

        TEST_CASE("AudioFrontend performs production PCM transport and native proven teardown", "[audio][frontend][preview]") {
            PreviewRig rig;
            rig.Activate();
            CHECK(rig.output->primingSilent);
            rig.samples.pcm.fill(0.0F);  // Prepared playback owns the immutable source, never producer buffers.
            rig.Control(AudioVoiceControl::Start);
            CHECK(std::abs(rig.output->left[8] - std::sqrt(0.5F)) < 2e-6F);
            rig.Control(AudioVoiceControl::Pause);
            CHECK(rig.output->left[8] == 0.0F);
            rig.Control(AudioVoiceControl::Resume);
            CHECK(rig.output->left[8] > 0.0F);
            rig.frontend->Close();
            CHECK(rig.frontend->Transport({rig.frontend->Snapshot().voice, AudioVoiceControl::Start}).HasError());
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            CHECK(rig.frontend->Snapshot().phase == AudioFrontendPhase::Closing);
            REQUIRE(rig.output->null->AdvanceCallback().HasValue());
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
            CHECK(rig.output->quiescingSilent);
            CHECK(rig.frontend->Snapshot().phase == AudioFrontendPhase::Closing);  // Silence is not detachment.
            REQUIRE(rig.output->null->AdvanceControl().HasValue());                // Native Stop.
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
            REQUIRE(rig.output->null->AdvanceControl().HasValue());  // Device Close.
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
            CHECK(rig.frontend->Snapshot().phase == AudioFrontendPhase::Closed);
            CHECK(rig.output->null->State() == Audio::Backend::NullAudioBackendState::Closed);
            CHECK(rig.registry->Snapshot(rig.frontend->Snapshot().voice).HasError());
            const auto callbacks = rig.output->callbackEntries;
            CHECK(rig.output->null->AdvanceCallback().HasError());
            CHECK(rig.output->callbackEntries == callbacks);
            CHECK(rig.frontend->Snapshot().pendingOperations == 0);
            CHECK(rig.frontend->Snapshot().retainedOperationResults == 3);
            std::array<AudioFrontendOperationResult, 3> results;
            REQUIRE(rig.frontend->DrainTransportResults(results) == 3);
            for (const auto &result : results) {
                CHECK(result.owner == MixerFixture::Owner);
                CHECK(result.acceptedSequence != 0);
                CHECK(result.disposition == AudioFrontendOperationDisposition::Applied);
            }
            CHECK(rig.frontend->DrainTransportResults(results) == 0);
        }

        TEST_CASE("Null device loss closes active playback and reconciles pending controls before releasing voice ownership",
                  "[audio][frontend][lifecycle][qualification]") {
            PreviewRig rig;
            rig.Activate();
            rig.Control(AudioVoiceControl::Start);
            const auto handle = rig.frontend->Snapshot().voice;
            const auto pending = rig.frontend->Transport({handle, AudioVoiceControl::Pause});
            REQUIRE(pending.HasValue());
            REQUIRE(pending.Value().status == AudioCommandStagingStatus::Ok);
            REQUIRE(rig.output->null->InjectDeviceLoss(Audio::Backend::DeviceLossCause::Disconnected).HasValue());
            const auto loss = rig.frontend->Pump({1, 1'000'000'000});
            REQUIRE(loss.HasError());
            CHECK(loss.ErrorValue().code.Value() == AudioErrors::DeviceLost.code.Value());
            CHECK(rig.frontend->Snapshot().phase == AudioFrontendPhase::Closing);
            CHECK_FALSE(rig.frontend->Snapshot().terminalVoice.has_value());
            CHECK(rig.registry->Snapshot(handle).HasValue());
            CHECK(rig.frontend->Transport({handle, AudioVoiceControl::Resume}).HasError());
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            REQUIRE(rig.output->null->AdvanceCallback().HasValue());
            CHECK(rig.frontend->Pump({1, 1'000'000'000}).HasError());
            CHECK(rig.registry->Snapshot(handle).HasValue());  // Silence/quiescence alone cannot release a voice.
            CHECK_FALSE(rig.frontend->Snapshot().terminalVoice.has_value());
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            CHECK(rig.frontend->Pump({1, 1'000'000'000}).HasError());
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            CHECK(rig.frontend->Pump({1, 1'000'000'000}).HasError());
            REQUIRE(rig.frontend->Snapshot().phase == AudioFrontendPhase::Closed);
            REQUIRE(rig.frontend->Snapshot().terminalVoice.has_value());
            CHECK(rig.frontend->Snapshot().terminalVoice->voice == handle);
            CHECK(rig.frontend->Snapshot().terminalVoice->state == AudioVoiceState::Cancelled);
            CHECK(rig.frontend->Snapshot().terminalVoice->terminalReason == AudioVoiceTerminalReason::Cancelled);
            CHECK(rig.registry->Snapshot(handle).HasError());
            CHECK(rig.frontend->Snapshot().pendingOperations == 0);
            std::array<AudioFrontendOperationResult, 2> results;
            REQUIRE(rig.frontend->DrainTransportResults(results) == 2);
            CHECK(results[0].disposition == AudioFrontendOperationDisposition::Applied);
            CHECK(results[1].acceptedSequence == pending.Value().sequence);
            CHECK(results[1].disposition == AudioFrontendOperationDisposition::Cancelled);
            CHECK(rig.frontend->DrainTransportResults(results) == 0);
            CHECK(rig.output->null->AdvanceCallback().HasError());
            CHECK(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
        }

        TEST_CASE("Audio document fences source changes and retains asynchronous preview until close", "[editor][audio][document]") {
            PreviewRig rig;
            auto opened = Editor::AudioEditorDocument::Open(Document(), 1);
            REQUIRE(opened.HasValue());
            auto document = std::move(opened).Value();
            CHECK(document.AttachPreview(2, rig.frontend).HasError());
            RetireOnExit retirement{document, *rig.output, Editor::AudioEditorDocumentPhase::Closed};
            REQUIRE(rig.frontend != nullptr);
            REQUIRE(document.AttachPreview(1, rig.frontend).HasValue());
            CHECK(document.StartPreview(1, {1, 1'000'000'000}).HasError());
            REQUIRE(document.SetFocused(1, true).HasValue());
            REQUIRE(document.StartPreview(1, {1, 1'000'000'000}).HasValue());
            CompleteOutputStart(document, *rig.output);
            const auto voice = document.Snapshot().preview->voice;
            CHECK(document.Transport(2, {voice, AudioVoiceControl::Start}).HasError());
            REQUIRE(document.Transport(1, {voice, AudioVoiceControl::Start}).Value().status == AudioCommandStagingStatus::Ok);
            REQUIRE(document.Pump({1, 1'000'000'000}).HasValue());
            REQUIRE(rig.output->null->AdvanceCallback().HasValue());
            CHECK(rig.output->left[8] > 0.0F);
            REQUIRE(document.SetFocused(1, false).HasValue());
            CHECK(document.Transport(1, {voice, AudioVoiceControl::Resume}).HasError());
            REQUIRE(document.Transport(1, {voice, AudioVoiceControl::Pause}).HasValue());
            REQUIRE(document.Reload(1, 2).HasValue());
            CHECK(document.Snapshot().previewRevision == 0);
            CHECK(document.Transport(1, {voice, AudioVoiceControl::Start}).HasError());
            CHECK(document.Transport(2, {voice, AudioVoiceControl::Start}).HasError());
            document.Close();
            CHECK(document.Snapshot().phase == Editor::AudioEditorDocumentPhase::Closing);
            REQUIRE(document.Pump({1, 1'000'000'000}).HasValue());
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            REQUIRE(rig.output->null->AdvanceCallback().HasValue());
            REQUIRE(document.Pump({1, 1'000'000'000}).HasValue());
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            REQUIRE(document.Pump({1, 1'000'000'000}).HasValue());
            REQUIRE(rig.output->null->AdvanceControl().HasValue());
            REQUIRE(document.Pump({1, 1'000'000'000}).HasValue());
            CHECK_FALSE(document.Snapshot().preview.has_value());
            CHECK(document.Snapshot().phase == Editor::AudioEditorDocumentPhase::Closed);
            CHECK(document.Snapshot().retainedTransportResults == 2);
            std::array<AudioFrontendOperationResult, 1> terminal;
            REQUIRE(document.DrainTransportResults(terminal) == 1);
            CHECK(terminal[0].disposition == AudioFrontendOperationDisposition::Applied);
            REQUIRE(document.DrainTransportResults(terminal) == 1);
            CHECK(terminal[0].disposition == AudioFrontendOperationDisposition::Cancelled);
            CHECK(document.DrainTransportResults(terminal) == 0);
            document.Close();
            CHECK(document.Pump({1, 1'000'000'000}).HasValue());
        }
    }  // namespace
}  // namespace Horo::Tests::VoiceRenderFixture
