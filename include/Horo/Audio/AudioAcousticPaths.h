#pragma once

/** @file AudioAcousticPaths.h
 * @brief Bounded off-callback diffraction and propagation results for acoustic control updates.
 */

#include "Horo/Audio/AudioAcousticQuery.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Horo::Audio {
    /** @brief Hard upper limit per accepted source/listener pair. */
    inline constexpr std::size_t MaximumAudioAcousticPaths = 8;
    /** @brief Maximum provider delay relative to the direct arrival, in seconds. */
    inline constexpr float MaximumAudioAcousticPathDelaySeconds = 2.0F;

    /** @brief One listener-relative arrival. The provider owns geometry and diffraction calculations. */
    struct AudioAcousticPath final {
        float delaySeconds{};
        std::array<float, 3> gains{}; /**< Linear amplitude transmission in low, middle and high bands, each in [0,1]. */
        Math::Vec3 direction;         /**< Unit vector toward arrival, with -Z forward, -X left and +Y up. */
    };

    /** @brief Owned fixed storage. Only the active prefix participates in validation or staging. */
    struct AudioAcousticPathSet final {
        std::array<AudioAcousticPath, MaximumAudioAcousticPaths> paths{};
        std::size_t count{};
    };

    /** @brief Validate a nonempty active prefix against hard path, delay, band and direction bounds.
     * @param paths Provider-owned numeric results, with no external geometry references.
     * @return True when every active arrival is finite and its squared direction length is within 0.0001 of unity.
     */
    [[nodiscard]] bool ValidateAudioAcousticPathSet(const AudioAcousticPathSet &paths) noexcept;

    /** @brief Per-source quality ceilings. Set maximumPaths to zero for basic occlusion alone. */
    struct AudioAcousticPathQuality final {
        std::size_t maximumPaths{MaximumAudioAcousticPaths};
        float maximumDelaySeconds{MaximumAudioAcousticPathDelaySeconds};

        /** @brief Check control and diagnostic limits. @return True for finite ceilings within the hard contract. */
        [[nodiscard]] bool IsValid() const noexcept;

        /** @brief Apply the same admission rules to provider results and diagnostic evidence.
         * @param arrivals Complete active prefix from a successful path solver.
         * @return Ok, InvalidCapabilities, InvalidResult or BudgetExceeded. No partial arrivals are admitted.
         */
        [[nodiscard]] AudioAcousticStatus Classify(const AudioAcousticPathSet &arrivals) const noexcept;
    };

    /** @brief Optional path solver outcome, independent of the basic occlusion result. */
    enum class AudioAcousticPathState : std::uint8_t {
        Unavailable,
        Failed,
        Ready
    };

    /** @brief One provider generation supplies both the direct occlusion and optional paths for the same query. */
    struct AudioAcousticPathResult final {
        AudioAcousticResult occlusion;
        AudioAcousticPathState state{AudioAcousticPathState::Unavailable};
        AudioAcousticPathSet arrivals;
    };

    /** @brief One occlusion batch. The stricter provider and budget cadence applies to both result components. */
    struct AudioAcousticPathUpdate final {
        std::uint64_t controlUpdate{};
        std::uint64_t elapsedMilliseconds{};
        AudioAcousticListenerHandle listener;
        AudioAcousticBudget budget;
        AudioAcousticPathQuality quality;
        std::span<const AudioAcousticPathResult> results;
        std::span<const AudioAcousticCandidate> candidates;
    };

    /** @brief Additional arrivals for one accepted result. Any non-Ok status leaves arrivals empty. */
    struct AudioAcousticPathOutcome final {
        AudioAcousticStatus status{AudioAcousticStatus::InvalidResult};
        AudioAcousticPathSet arrivals;
        AudioAcousticProviderId provider; /**< Source of the direct result, including when path processing degraded. */
        std::uint64_t providerGeneration{};
    };

    /** @brief AUD-006 dispatch and scalar outcomes plus one path outcome per input result, in source result order. */
    struct AudioAcousticPathReport final {
        AudioAcousticReport control;
        std::array<AudioAcousticPathOutcome, MaximumAudioAcousticSources> results{};
        std::size_t resultCount{};
        std::uint64_t controlUpdate{};
        std::uint64_t elapsedMilliseconds{};
        AudioAcousticListenerHandle listener;
        AudioAcousticPathQuality quality;
    };

    /** @brief Advance an occlusion ledger and admit extra arrivals only for accepted direct results.
     * @param ledger Host-configured batch ledger with generation-safe source bindings.
     * @param update Complete non-RT tick. Provider and profile share one query and one deadline per source.
     * @param report Caller storage, unchanged on structural error. Consume only the corresponding input prefixes.
     * @return Batch status. For each accepted scalar use basic occlusion alone if its path outcome is non-Ok.
     */
    [[nodiscard]] AudioAcousticStatus AdvanceAudioAcousticPaths(AudioAcousticQueryLedger &ledger, const AudioAcousticPathUpdate &update,
                                                                AudioAcousticPathReport &report) noexcept;
}  // namespace Horo::Audio
