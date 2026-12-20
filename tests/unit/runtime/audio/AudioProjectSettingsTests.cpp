#include "AudioSpatialTestFixture.h"
#include "Horo/Audio/AudioProjectSettings.h"
#include "MixerTestFixture.h"

namespace {
    namespace MF = Horo::Tests::MixerFixture;
    using enum AudioProjectStatus;

    struct Project final {
        AudioProjectSettings settings;
        AudioProjectQualityOverride overrides;
        AudioDeviceEpoch epoch{{MF::Owner, 1, 2}, 3, 4};
        AudioBackendProbe backend;
        AudioDeviceSnapshot devices;
        AudioNegotiatedDeviceFormat format;
        AudioSpatialRegistration spatial;
        MixerAssetSchema schema = MF::Asset();
        Assets::AssetId asset = Assets::AssetId::FromBytes({19});
        AudioProjectCandidate candidate{backend, devices, format,         epoch, AudioFocusHostMode::PackagedGame, 1, spatial,
                                        asset,   schema,  MF::Identity(), {}};

        Project() {
            settings.defaultMixer = asset;
            settings.spatializer = CoreStereoProviderId();
            backend.compiled = true;
            backend.hostSupported = true;
            backend.availability = AudioBackendAvailability::Available;
            backend.revision = 8;
            backend.features.fill(AudioCapabilitySupport::Unsupported);
            devices.owner = MF::Owner;
            devices.revision = 2;
            devices.devices.push_back({epoch.device, "Headless", AudioDeviceClass::Headless});
            devices.defaults.multimedia = epoch.device;
            format.device = epoch.device;
            format.discoveryRevision = devices.revision;
            format.formatRevision = epoch.formatRevision;
            format.effective = {48000, MF::Profile().outputLayout};
            format.nativeSignal = format.effective;
            format.nativeChannelForHoro = {0, 1};
            format.callbackFrames = 256;
            spatial.generation = 1;
            spatial.epoch = epoch;
        }

        AudioProjectAdmission Check(const AudioProjectStatus expected) const {
            auto result = PreflightAudioProject(settings, overrides, candidate);
            REQUIRE(result.status == expected);
            REQUIRE(static_cast<bool>(result.plan) == (expected == Accepted));
            return result;
        }
    };

    TEST_CASE("Quality overrides feed a real graph and spatial voice without changing project or discovery facts",
              "[audio][project][quality]") {
        Project p;
        p.overrides.period = {16, 16, 16};
        p.overrides.latency = AudioLatencyProfile::Interactive;
        p.overrides.mixer = AudioProjectBudgets{8};
        p.format.callbackFrames = 16;
        auto result = p.Check(Accepted);
        REQUIRE(result.exclusiveMode == AudioCapabilitySupport::Unsupported);
        REQUIRE(result.quality.latency == AudioLatencyProfile::Interactive);
        REQUIRE(result.mixer.maximumVoices == 8);
        REQUIRE(result.mixer.maximumFrames == 16);
        REQUIRE(result.spatial.voice.conversion.maximumOutputFrames == result.mixer.maximumFrames);
        REQUIRE(result.selected == CoreStereoProviderId());
        REQUIRE(result.fallback == SpatialFallbackReason::None);
        REQUIRE(p.settings.quality.period.preferredFrames == 256);
        REQUIRE(p.settings.quality.mixer.voices == 256);
        REQUIRE(p.devices.revision == 2);
        REQUIRE(p.backend.revision == 8);
        MF::Signal signal(result.plan, 0.125F);
        REQUIRE(signal.publication.AdoptAndRender(signal.voices, signal.output.View()).status == MixerRenderStatus::Rendered);
        REQUIRE(signal.output.left[0] == 0.125F);
        MF::ShutDown(*signal.publication.runtime, signal.output);
    }

    TEST_CASE("Local device selection cannot mask stale handles or undeclared sample-rate conversion", "[audio][project][quality]") {
        Project p;
        p.settings.device = AudioDefaultDeviceRole::Communications;
        REQUIRE(p.Check(DeviceRejected).negotiation.selection.status == AudioDeviceResolutionStatus::Unavailable);
        p.candidate.localDevice = p.epoch.device;
        ++p.candidate.localDevice->generation;
        REQUIRE(p.Check(DeviceRejected).negotiation.status == AudioDeviceNegotiationStatus::SelectionFailed);
        p.candidate.localDevice = p.epoch.device;
        p.overrides.sampleRate = 44100;
        const auto quality = ResolveAudioProjectQuality(p.settings.quality, p.overrides);
        const auto request = MakeAudioProjectRequest(p.settings, quality, p.candidate.localDevice);
        REQUIRE(std::get<AudioDeviceId>(request.device) == p.epoch.device);
        REQUIRE(request.preferred.sampleRate == 44100);
        REQUIRE(p.Check(DeviceRejected).negotiation.status == AudioDeviceNegotiationStatus::UnadmittedFormat);
        p.format.effective = request.preferred;
        p.format.rateConversion = AudioDeviceRateConversion::PreparedResampler;
        REQUIRE(p.Check(DeviceRejected).negotiation.status == AudioDeviceNegotiationStatus::UnsupportedRateConversion);
        p.settings.nativeRate = AudioDeviceRatePolicy::AllowPreparedResampler;
        const auto accepted = p.Check(Accepted);
        REQUIRE(accepted.spatial.voice.conversion.outputRate == 44100);
        REQUIRE(accepted.mixer.sampleRate == 44100);
        REQUIRE(p.format.nativeSignal.sampleRate == 48000);
        REQUIRE(p.settings.device == AudioDefaultDeviceRole::Communications);
        ++p.devices.revision;
        REQUIRE(p.Check(DeviceRejected).negotiation.status == AudioDeviceNegotiationStatus::StaleDevice);
    }

    TEST_CASE("Project quality errors precede device loss and stale clock evidence", "[audio][project][quality]") {
        Project p;
        p.candidate.clockDiscontinuityRevision = 0;
        p.backend.availability = AudioBackendAvailability::Unavailable;
        p.settings.nativeRate = static_cast<AudioDeviceRatePolicy>(255);
        p.overrides.hrtf = static_cast<HrtfQuality>(255);
        p.Check(InvalidHrtfQuality);
        p.overrides.hrtf.reset();
        p.Check(InvalidRatePolicy);
        p.settings.nativeRate = AudioDeviceRatePolicy::Exact;
        p.Check(BackendUnavailable);
        p.backend.availability = AudioBackendAvailability::Available;
        CHECK(p.Check(StaleEpoch).negotiation.status == AudioDeviceNegotiationStatus::Accepted);
        p.candidate.clockDiscontinuityRevision = 1;
        p.Check(Accepted);
    }

    TEST_CASE("Project preflight distinguishes unsupported backend, focus, mixer and device requirements", "[audio][project]") {
        Project p;
        SECTION("headless cannot advertise exclusive output") {
            p.settings.requireExclusiveMode = true;
            REQUIRE(p.Check(ExclusiveModeUnavailable).exclusiveMode == AudioCapabilitySupport::Unsupported);
            p.backend.features[static_cast<std::size_t>(AudioBackendCapability::ExclusiveMode)] = AudioCapabilitySupport::Available;
            p.Check(InvalidProbe);
        }
        SECTION("exclusive backend support does not prove endpoint mode admission") {
            p.settings.requireExclusiveMode = true;
            p.settings.backend = p.backend.backend = p.devices.backend = AudioBackendKind::PipeWire;
            p.devices.devices[0].deviceClass = AudioDeviceClass::Virtual;
            p.backend.features[static_cast<std::size_t>(AudioBackendCapability::ExclusiveMode)] = AudioCapabilitySupport::Available;
            p.Check(EndpointExclusiveUnavailable);
            p.candidate.endpointExclusive = AudioCapabilitySupport::Available;
            p.Check(Accepted);
        }
        SECTION("bad sample rate") {
            p.overrides.sampleRate = 0;
            p.Check(InvalidSampleRate);
        }
        SECTION("unknown quality policy") {
            p.overrides.latency = static_cast<AudioLatencyProfile>(255);
            p.Check(InvalidLatency);
        }
        SECTION("stale role masked by endpoint override") {
            p.candidate.localDevice = p.epoch.device;
            p.settings.device = static_cast<AudioDefaultDeviceRole>(255);
            p.Check(InvalidDeviceRole);
        }
        SECTION("insufficient core coefficient storage") {
            p.overrides.maximumCoefficientBytes = 0;
            p.Check(SpatializerRejected);
        }
        SECTION("wrong host composition") {
            p.settings.backend = AudioBackendKind::PipeWire;
            p.Check(BackendMismatch);
        }
        SECTION("service loss") {
            p.backend.availability = AudioBackendAvailability::Unavailable;
            p.Check(BackendUnavailable);
        }
        SECTION("interruption must mute or pause") {
            p.settings.focus.onDeviceInterrupted = AudioFocusBehavior::Continue;
            REQUIRE(p.Check(InvalidFocus).failure);
        }
        SECTION("stale registration") {
            ++p.spatial.epoch.callbackEpoch;
            p.Check(StaleEpoch);
        }
        SECTION("wrong default mixer") {
            p.settings.defaultMixer = Assets::AssetId::FromBytes({11});
            p.Check(MixerMismatch);
        }
        SECTION("invalid period") {
            p.overrides.period = {256, 128, 512};
            p.Check(InvalidPeriod);
        }
        SECTION("unsupported device period") {
            p.overrides.period = {64, 128, 128};
            REQUIRE(p.Check(DeviceRejected).negotiation.status == AudioDeviceNegotiationStatus::InvalidPeriod);
        }
        SECTION("zero is a real override") {
            p.overrides.mixer = AudioProjectBudgets{0};
            REQUIRE(p.Check(InvalidBudgets).failure);
        }
        SECTION("valid budget cannot hold the default graph") {
            p.overrides.mixer = AudioProjectBudgets{8, 64};
            REQUIRE(p.Check(MixerRejected).failure);
        }
    }

    TEST_CASE("An HRTF budget may degrade optional stereo but cannot waive required binaural processing", "[audio][project][spatial]") {
        Project p;
        SpatialTests::SpatialFixture bank;
        p.spatial.bank = bank.offer.bank;
        p.settings.spatializer = HrtfProviderId();
        p.settings.bankProfile = bank.profile.bankProfile;
        p.settings.bankRevision = bank.profile.bankRevision;
        p.settings.required = SpatialVoiceCapability::BinauralHrtf;
        REQUIRE(p.Check(Accepted).selected == HrtfProviderId());
        p.overrides.maximumHrtfProducts = 0;
        REQUIRE(p.Check(SpatializerRejected).failure);
        p.settings.providerPolicy = SpatialVoicePolicy::AllowCoreStereoFallback;
        REQUIRE(p.Check(SpatializerRejected).failure);
        p.settings.required = SpatialVoiceCapability::StereoPanning;
        const auto degraded = p.Check(Accepted);
        REQUIRE(degraded.selected == CoreStereoProviderId());
        REQUIRE(degraded.fallback == SpatialFallbackReason::PreparationFailed);
        p.spatial.bank.reset();
        REQUIRE(p.Check(Accepted).fallback == SpatialFallbackReason::Unavailable);
        p.settings.providerPolicy = SpatialVoicePolicy::RequireExact;
        REQUIRE(p.Check(SpatializerRejected).failure);
    }
}  // namespace
