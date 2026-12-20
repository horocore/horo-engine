#include "Horo/Audio/AudioBuildDiagnostics.h"

#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <string>
#include <utility>

namespace Horo::Audio {
    namespace {
        using Repair = AudioBuildRepair;

        /** @brief Stable reason and property path with a concrete human-facing repair. */
        struct FindingSpec final {
            const char *code;
            const char *path;
            Repair repair;
            const char *suggestion;
        };

        constexpr FindingSpec Definition{"audio.build.invalid_definition", "definition", Repair::CorrectDefinition,
                                         "Check the sound schema version, source and playback defaults."};
        constexpr FindingSpec Asset{"audio.build.missing_asset", "source.target", Repair::RelinkSource,
                                    "Restore the referenced asset or select a source of the required kind."};
        constexpr FindingSpec Contract{"audio.build.contract_mismatch", "source.target.contractVersion", Repair::SelectProvider,
                                       "Select a provider version that supports the required contract."};
        constexpr FindingSpec Bus{"audio.build.missing_bus", "playback.bus", Repair::SelectBus,
                                  "Select an existing bus or clear the explicit route."};
        constexpr FindingSpec Provider{"audio.build.missing_provider", "source.target.contribution", Repair::SelectProvider,
                                       "Enable the required contribution for this target or replace the extension source."};
        constexpr FindingSpec Media{"audio.build.invalid_media", "source.media", Repair::ReimportMedia,
                                    "Reimport the source and verify its decoded frame count and format."};
        constexpr FindingSpec Codec{"audio.build.unsupported_encoding", "source.media.encoded", Repair::Transcode,
                                    "Transcode to a container, codec and representation supported by the target."};
        constexpr FindingSpec Layout{"audio.build.unsupported_layout", "source.media.decoded.format.layout", Repair::RemapChannels,
                                     "Choose a supported channel layout and explicitly remap the source channels."};
        constexpr FindingSpec Memory{"audio.build.resident_budget", "source.media.decoded.frameCount", Repair::ReduceResidency,
                                     "Shorten the clip, select a streamed source or increase the target residency budget."};

        /** @brief Copy navigable evidence while leaving build session, retention and dispatch ownership with the host. */
        void Add(AudioBuildReport &report, const AudioBuildInput &input, const FindingSpec &spec, const Error &error, std::string reason) {
            Diagnostic diagnostic{DiagnosticCode{spec.code}, DiagnosticSeverity::Error,
                                  "Sound " + input.object.Asset().ToString() + " " + reason + " " + spec.suggestion, input.location,
                                  spec.path};
            report.findings.push_back({input.object, std::move(diagnostic), error.code,
                                       ClassifyAudioFailure(error, AudioFailureOrigin::RequestOrCandidate), spec.repair});
        }

        /** @brief Extract the referenced asset after authored reference validation. */
        [[nodiscard]] Assets::AssetId ReferencedAsset(const AudioSoundReference &reference) {
            if (const auto *clip = std::get_if<AudioClipId>(&reference.target))
                return clip->Asset();
            if (const auto *sound = std::get_if<AudioSoundId>(&reference.target))
                return sound->Asset();
            return std::get<AudioSoundExtensionReference>(reference.target).definition.Asset();
        }

        /** @brief Distinguish a known provider with an incompatible contract from a missing source. */
        void ReportMismatch(AudioBuildReport &report, const AudioBuildInput &input, const AudioSoundReference &resolved) {
            const auto &reference = input.definition.source;
            const auto *requested = std::get_if<AudioSoundExtensionReference>(&reference.target);
            const auto *actual = std::get_if<AudioSoundExtensionReference>(&resolved.target);
            const auto error = MakeError(AudioErrors::SoundReferenceInvalid);
            if (!requested || !actual || resolved.kind != reference.kind || requested->definition != actual->definition ||
                requested->contribution != actual->contribution || !actual->contractVersion.major) {
                Add(report, input, Asset, error, "cannot resolve source asset " + ReferencedAsset(reference).ToString() + ".");
                return;
            }
            const auto version = [](AudioSoundDefinitionSchemaVersion value) {
                return std::to_string(value.major) + "." + std::to_string(value.minor);
            };
            Add(report, input, Contract, error,
                "requires contract " + version(requested->contractVersion) + " for provider " +
                    std::to_string(requested->contribution.Value()) + " and source " + requested->definition.Asset().ToString() +
                    " but resolved " + version(actual->contractVersion) + ".");
        }

        /** @brief Resolve target declarations independently so a missing source cannot hide a broken route. */
        void CheckBindings(AudioBuildReport &report, const AudioBuildInput &input, const AudioBuildTarget &target) {
            const auto &bus = input.definition.playback.bus;
            if (bus && std::ranges::find(target.buses, *bus, &MixerBusDescriptor::id) == target.buses.end())
                Add(report, input, Bus, MakeError(AudioErrors::GraphBuildFailed),
                    "routes to missing bus " + std::to_string(bus->Value()) + ".");
            const auto *extension = std::get_if<AudioSoundExtensionReference>(&input.definition.source.target);
            if (extension && std::ranges::find(target.providers, extension->contribution) == target.providers.end())
                Add(report, input, Provider, MakeError(AudioErrors::ProviderUnavailable),
                    "requires missing provider " + std::to_string(extension->contribution.Value()) + ".");
        }

        /** @brief Report decoded extent even when an independent target capability is unavailable. */
        void CheckMedia(AudioBuildReport &report, const AudioBuildInput &input, const AudioBuildMedia &media,
                        const AudioBuildTarget &target) {
            if (const auto resolved = target.formats.Resolve(media.encoded); resolved.HasError())
                Add(report, input, Codec, resolved.ErrorValue(),
                    "uses unsupported codec " + std::to_string(media.encoded.codec.value) + " in container " +
                        std::to_string(media.encoded.container.value) + ".");
            const auto &decoded = media.decoded;
            if (const auto valid = ValidateAudioMediaDescriptor(decoded); valid.HasError()) {
                Add(report, input, Media, valid.ErrorValue(), "has an invalid decoded frame count or format.");
                return;
            }
            const auto &layout = decoded.format.layout;
            if (std::ranges::find(target.layouts, layout) == target.layouts.end())
                Add(report, input, Layout, MakeError(AudioErrors::SourceUnsupported),
                    "uses an unsupported " + std::to_string(layout.orderedChannels.size()) + "-channel layout.");
            const auto frameBytes = layout.orderedChannels.size() * sizeof(AudioSample);
            // The media contract caps frames at 2^40 and channels at 64 before this multiplication.
            report.decodedBytes = decoded.frameCount * frameBytes;
            if (input.definition.source.kind == AudioSoundReferenceKind::Clip && *report.decodedBytes > target.maximumResidentBytes) {
                const auto error =
                    AudioErrors::BudgetFailure(AudioErrors::MemoryBudgetExceeded, DiagnosticCode{"audio.budget.resident_bytes"},
                                               *report.decodedBytes, target.maximumResidentBytes);
                Add(report, input, Memory, error, "exceeds the resident PCM budget in bytes. " + error.diagnostics.front().message);
            }
        }
    }  // namespace

    /** @copydoc DiagnoseAudioBuild */
    Result<AudioBuildReport> DiagnoseAudioBuild(const AudioBuildInput &input, const AudioBuildSource &source,
                                                const AudioBuildTarget &target) {
        if (!input.object.IsValid())
            return Result<AudioBuildReport>::Failure(MakeError(AudioErrors::IdentityInvalid));
        AudioBuildReport report;
        if (const auto valid = ValidateAudioSoundDefinition(input.definition); valid.HasError()) {
            Add(report, input, Definition, valid.ErrorValue(), "has an invalid definition.");
            return Result<AudioBuildReport>::Success(std::move(report));
        }
        const auto &reference = input.definition.source;
        if (reference != source.reference)
            ReportMismatch(report, input, source.reference);
        CheckBindings(report, input, target);
        if (reference == source.reference) {
            if (source.media)
                CheckMedia(report, input, *source.media, target);
            else if (reference.kind == AudioSoundReferenceKind::Clip || reference.kind == AudioSoundReferenceKind::Stream)
                Add(report, input, Media, MakeError(AudioErrors::SourceInvalid), "has no decoded media facts.");
        }
        return Result<AudioBuildReport>::Success(std::move(report));
    }
}  // namespace Horo::Audio
