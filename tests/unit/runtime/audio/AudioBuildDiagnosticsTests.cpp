#include "Horo/Audio/AudioBuildDiagnostics.h"
#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <string>

namespace Horo::Audio {
    namespace {
        struct BuildFixture final {
            AudioClipId clip = AudioClipId::Create(Assets::AssetId::FromBytes({1})).Value();
            AudioSoundId sound = AudioSoundId::Create(Assets::AssetId::FromBytes({2})).Value();
            AudioBuildInput input{sound, {"Content/Music.sound", 23, 8}, {.source = AudioSoundReference::ForClip(clip).Value()}};
            std::array<AudioContainerDescriptor, 1> containers{{{AudioContainerIds::Ogg, "Ogg"}}};
            std::array<AudioCodecDescriptor, 2> codecs{{{AudioCodecIds::Vorbis, "Vorbis"}, {AudioCodecIds::Opus, "Opus"}}};
            std::array<AudioMediaFormatBinding, 1> bindings{{{AudioContainerIds::Ogg, AudioCodecIds::Vorbis, std::nullopt}}};
            AudioMediaFormatRegistry registry = AudioMediaFormatRegistry::Create({containers, codecs, bindings}).Value();
            std::array<AudioChannelLayout, 1> layouts{MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)};
            std::array<MixerBusDescriptor, 1> buses{{{AudioBusId::Create(11).Value()}}};
            std::array<AudioContributionId, 1> providers{AudioContributionId::Create(14).Value()};
            AudioBuildTarget target{registry, layouts, buses, providers, 800};
            AudioBuildSource source{input.definition.source, AudioBuildMedia{bindings.front(), {{48'000, layouts.front()}, 100}}};

            BuildFixture() {
                buses.front().displayName = "Master";
                buses.front().layout = layouts.front();
                buses.front().role = MixerBusRole::MasterOutput;
                input.definition.playback.bus = buses.front().id;
            }

            AudioBuildReport Diagnose() const {
                auto result = DiagnoseAudioBuild(input, source, target);
                REQUIRE(result.HasValue());
                return std::move(result).Value();
            }
        };
    }  // namespace

    TEST_CASE("An exact Audio build binding reports decoded memory without reclassifying streams as resident", "[audio][build]") {
        BuildFixture f;
        const auto report = f.Diagnose();
        CHECK(report.findings.empty());
        CHECK(report.decodedBytes == 800);
        f.source.reference = f.input.definition.source = AudioSoundReference::ForStream(f.sound).Value();
        f.target.maximumResidentBytes = 1;
        const auto stream = f.Diagnose();
        CHECK(stream.findings.empty());
        CHECK(stream.decodedBytes == 800);
    }

    TEST_CASE("Unresolved references retain independent bus and provider repairs and owned navigation", "[audio][build]") {
        BuildFixture f;
        const auto target = AudioSoundId::Create(Assets::AssetId::FromBytes({7})).Value();
        f.input.definition.source = AudioSoundReference::ForExtension(f.providers.front(), target).Value();
        f.target.providers = {};
        f.target.buses = {};
        const auto report = f.Diagnose();
        f.input.location = {};
        CHECK_FALSE(report.decodedBytes);
        REQUIRE(report.findings.size() == 3);
        const auto &asset = report.findings[0];
        const auto &bus = report.findings[1];
        const auto &provider = report.findings[2];
        CHECK(asset.repair == AudioBuildRepair::RelinkSource);
        CHECK(asset.diagnostic.code.Value() == "audio.build.missing_asset");
        CHECK(asset.diagnostic.message.find(target.Asset().ToString()) != std::string::npos);
        CHECK(asset.diagnostic.path == "source.target");
        CHECK(bus.repair == AudioBuildRepair::SelectBus);
        CHECK(bus.diagnostic.message.find("bus 11") != std::string::npos);
        CHECK(bus.diagnostic.path == "playback.bus");
        CHECK(bus.recovery.area == AudioFailureArea::Graph);
        CHECK(provider.repair == AudioBuildRepair::SelectProvider);
        CHECK(provider.diagnostic.message.find("provider 14") != std::string::npos);
        CHECK(provider.cause.Value() == AudioErrors::ProviderUnavailable.code.Value());
        CHECK(provider.recovery.area == AudioFailureArea::Provider);
        for (const auto &finding : report.findings) {
            CHECK(finding.object == f.sound);
            CHECK(finding.diagnostic.location.source == "Content/Music.sound");
            CHECK(finding.diagnostic.location.line == 23);
            CHECK(finding.diagnostic.location.column == 8);
            CHECK(finding.diagnostic.message.find(f.sound.Asset().ToString()) != std::string::npos);
            CHECK(finding.diagnostic.severity == DiagnosticSeverity::Error);
            CHECK(finding.recovery.recognized);
            CHECK(finding.recovery.activeState == AudioActiveStatePolicy::Preserve);
        }
    }

    TEST_CASE("An extension contract mismatch identifies both versions without misreporting a missing asset", "[audio][build]") {
        BuildFixture f;
        const auto target = AudioSoundId::Create(Assets::AssetId::FromBytes({7})).Value();
        const auto provider = f.providers.front();
        f.input.definition.source = AudioSoundReference::ForExtension(provider, target, {2, 4}).Value();
        f.source.reference = AudioSoundReference::ForExtension(provider, target, {2, 3}).Value();
        f.target.buses = {};
        const auto report = f.Diagnose();
        REQUIRE(report.findings.size() == 2);
        CHECK_FALSE(report.decodedBytes);
        CHECK(report.findings.back().repair == AudioBuildRepair::SelectBus);
        const auto &contract = report.findings.front();
        CHECK(contract.object == f.sound);
        CHECK(contract.diagnostic.code.Value() == "audio.build.contract_mismatch");
        CHECK(contract.diagnostic.path == "source.target.contractVersion");
        CHECK(contract.diagnostic.location.line == 23);
        CHECK(contract.repair == AudioBuildRepair::SelectProvider);
        CHECK(contract.diagnostic.message.find(target.Asset().ToString()) != std::string::npos);
        CHECK(contract.diagnostic.message.find("provider 14") != std::string::npos);
        CHECK(contract.diagnostic.message.find("requires contract 2.4") != std::string::npos);
        CHECK(contract.diagnostic.message.find("resolved 2.3") != std::string::npos);

        f.source.reference = AudioSoundReference::ForExtension(AudioContributionId::Create(15).Value(), target, {2, 3}).Value();
        const auto unrelated = f.Diagnose();
        REQUIRE(unrelated.findings.size() == 2);
        CHECK(unrelated.findings.front().repair == AudioBuildRepair::RelinkSource);
    }

    TEST_CASE("Target tuple, channel semantics and PCM costs are diagnosed independently", "[audio][build]") {
        BuildFixture f;
        f.source.media->encoded.codec = AudioCodecIds::Opus;
        std::ranges::reverse(f.layouts[0].orderedChannels);
        f.target.maximumResidentBytes = 799;
        const auto report = f.Diagnose();
        REQUIRE(report.findings.size() == 3);
        CHECK(report.decodedBytes == 800);
        const auto &codec = report.findings[0];
        CHECK(codec.cause.Value() == AudioErrors::FormatCombinationUnsupported.code.Value());
        CHECK(codec.repair == AudioBuildRepair::Transcode);
        CHECK(codec.diagnostic.path == "source.media.encoded");
        const auto &layout = report.findings[1];
        CHECK(layout.repair == AudioBuildRepair::RemapChannels);
        CHECK(layout.diagnostic.code.Value() == "audio.build.unsupported_layout");
        const auto &memory = report.findings[2];
        CHECK(memory.repair == AudioBuildRepair::ReduceResidency);
        CHECK(memory.cause.Value() == AudioErrors::MemoryBudgetExceeded.code.Value());
        CHECK(memory.recovery.action == AudioRecoveryAction::ReleaseCapacity);
        CHECK(memory.diagnostic.message.find("800") != std::string::npos);
        CHECK(memory.diagnostic.message.find("799") != std::string::npos);
        f.source.media->encoded.codec = AudioCodecId{999};
        CHECK(f.Diagnose().findings.front().cause.Value() == AudioErrors::FormatCodecUnknown.code.Value());
    }

    TEST_CASE("The largest valid media extent retains a wide resident estimate", "[audio][build]") {
        BuildFixture f;
        f.source.media->decoded.frameCount = 1ULL << 40U;
        f.target.maximumResidentBytes = 1ULL << 43U;
        const auto report = f.Diagnose();
        CHECK(report.findings.empty());
        CHECK(report.decodedBytes == (1ULL << 43U));
        --f.target.maximumResidentBytes;
        const auto exceeded = f.Diagnose();
        REQUIRE(exceeded.findings.size() == 1);
        CHECK(exceeded.findings.front().repair == AudioBuildRepair::ReduceResidency);
    }

    TEST_CASE("Invalid metadata cannot produce a wrapped or misleading memory estimate", "[audio][build]") {
        BuildFixture f;
        SECTION("Missing facts") {
            f.source.media.reset();
        }
        SECTION("Zero frames") {
            f.source.media->decoded.frameCount = 0;
        }
        SECTION("Oversize frames") {
            f.source.media->decoded.frameCount = std::numeric_limits<std::uint64_t>::max();
        }
        SECTION("Empty channel layout") {
            f.source.media->decoded.format.layout = {};
        }
        const auto report = f.Diagnose();
        CHECK_FALSE(report.decodedBytes);
        REQUIRE(report.findings.size() == 1);
        CHECK(report.findings.front().repair == AudioBuildRepair::ReimportMedia);
    }

    TEST_CASE("Sound identity and reference kind constrain diagnostic ownership", "[audio][build]") {
        BuildFixture f;
        SECTION("Unknown owner cannot be navigated") {
            f.input.object = {};
            const auto result = DiagnoseAudioBuild(f.input, f.source, f.target);
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == AudioErrors::IdentityInvalid.code.Value());
        }
        SECTION("A matching UUID of the wrong source kind supplies no media") {
            f.input.definition.source = AudioSoundReference::ForStream(AudioSoundId::Create(f.clip.Asset()).Value()).Value();
            const auto report = f.Diagnose();
            REQUIRE(report.findings.size() == 1);
            CHECK(report.findings.front().repair == AudioBuildRepair::RelinkSource);
            CHECK_FALSE(report.decodedBytes);
        }
        SECTION("Malformed authored variant cannot reach lookup") {
            f.input.definition.source.target = f.sound;
            const auto report = f.Diagnose();
            REQUIRE(report.findings.size() == 1);
            CHECK(report.findings.front().repair == AudioBuildRepair::CorrectDefinition);
            CHECK(report.findings.front().cause.Value() == AudioErrors::SoundReferenceInvalid.code.Value());
        }
        SECTION("Extension with an exact definition and contribution requires no clip") {
            f.input.definition.source = AudioSoundReference::ForExtension(f.providers.front(), f.sound).Value();
            f.source = {f.input.definition.source, std::nullopt};
            const auto report = f.Diagnose();
            CHECK(report.findings.empty());
            CHECK_FALSE(report.decodedBytes);
        }
    }
}  // namespace Horo::Audio
