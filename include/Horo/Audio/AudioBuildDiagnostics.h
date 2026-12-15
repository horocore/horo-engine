#pragma once

/** @file AudioBuildDiagnostics.h
 * @brief Control-side validation of authored sound bindings against one build target.
 */

#include "Horo/Audio/AudioAssetSchema.h"
#include "Horo/Audio/AudioFailureRecovery.h"
#include "Horo/Audio/AudioMediaFormatRegistry.h"
#include "Horo/Audio/AudioSoundReference.h"
#include "Horo/Audio/MixerAssetSchema.h"
#include "Horo/Foundation/Diagnostics.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Horo::Audio {
    /** @brief Exact container binding and decoded presentation, supplied by the existing media owner. */
    struct AudioBuildMedia final {
        AudioMediaFormatBinding encoded;
        AudioMediaDescriptor decoded;
    };

    /** @brief One host lookup. Leave reference unassigned for an absent asset. Clips and streams require media facts. */
    struct AudioBuildSource final {
        AudioSoundReference reference;
        std::optional<AudioBuildMedia> media;
    };

    /** @brief Borrowed target capabilities. Layout matching includes semantic channel order. */
    struct AudioBuildTarget final {
        const AudioMediaFormatRegistry &formats;
        std::span<const AudioChannelLayout> layouts;
        std::span<const MixerBusDescriptor> buses;
        std::span<const AudioContributionId> providers;
        std::uint64_t maximumResidentBytes{}; /**< Per-clip decoded PCM limit. Stream payloads use independent ring budgets. */
    };

    /** @brief Authored sound and host-owned navigation origin. The host resolves and authorizes source navigation. */
    struct AudioBuildInput final {
        AudioSoundId object;
        SourceLocation location;
        AudioSoundDefinition definition;
    };

    /** @brief Suggested user action, independent of automatic runtime recovery or editor commands. */
    enum class AudioBuildRepair : std::uint8_t {
        CorrectDefinition,
        RelinkSource,
        SelectBus,
        SelectProvider,
        ReimportMedia,
        Transcode,
        RemapChannels,
        ReduceResidency
    };

    /** @brief Owned Foundation diagnostic, exact failure identity and non-executing repair recommendation. */
    struct AudioBuildFinding final {
        AudioSoundId object;
        Diagnostic diagnostic;
        ErrorCode cause;
        AudioFailureDecision recovery;
        AudioBuildRepair repair{};
    };

    /** @brief One candidate report. Findings are independent errors in deterministic field order. */
    struct AudioBuildReport final {
        std::optional<std::uint64_t> decodedBytes; /**< Full decoded binary32 sample extent, excluding metadata and allocator overhead. */
        std::vector<AudioBuildFinding> findings;
    };

    /** @brief Diagnose one sound without resolving files, invoking providers or creating a Build Output session.
     * @param input Exact authored object, source location and definition.
     * @param source Host lookup for this definition. Mismatched identities never contribute media facts.
     * @param target Immutable capabilities and resource policy for this build.
     * @return Owned report, or IdentityInvalid if the host omitted the object identity.
     * @throws std::bad_alloc When diagnostic storage cannot be allocated.
     */
    [[nodiscard]] Result<AudioBuildReport> DiagnoseAudioBuild(const AudioBuildInput &input, const AudioBuildSource &source,
                                                              const AudioBuildTarget &target);
}  // namespace Horo::Audio
