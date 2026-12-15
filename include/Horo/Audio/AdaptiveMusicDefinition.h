#pragma once

/** @file AdaptiveMusicDefinition.h
 * @brief Owned musical policy data for a gameplay or package orchestrator over the Audio transport.
 */

#include "Horo/Audio/AudioMusicTransition.h"

#include <span>
#include <vector>

namespace Horo::Audio {
    struct AdaptiveMusicDefinitionTag;
    struct AdaptiveMusicStateTag;
    struct AdaptiveMusicSegmentTag;
    struct AdaptiveMusicStemTag;
    struct AdaptiveMusicRuleTag;
    using AdaptiveMusicDefinitionId = AudioAssetIdentity<AdaptiveMusicDefinitionTag>;
    using AdaptiveMusicStateId = AudioStableIdentity<AdaptiveMusicStateTag>;
    using AdaptiveMusicSegmentId = AudioStableIdentity<AdaptiveMusicSegmentTag>;
    using AdaptiveMusicStemId = AudioStableIdentity<AdaptiveMusicStemTag>;
    using AdaptiveMusicRuleId = AudioStableIdentity<AdaptiveMusicRuleTag>;

    inline constexpr std::size_t MaximumAdaptiveMusicStates = 64;
    inline constexpr std::size_t MaximumAdaptiveMusicSegments = 64;
    inline constexpr std::size_t MaximumAdaptiveMusicParameters = 32;
    inline constexpr std::size_t MaximumAdaptiveMusicRules = 256;

    /** @brief One synchronized layer. Stem IDs are unique within a segment and may recur in another. */
    struct AdaptiveMusicStem final {
        AdaptiveMusicStemId id;
        AudioClipId clip;
        std::uint32_t begin{}; /**< First decoded frame after trim. */
        std::uint32_t end{};   /**< Exclusive decoded end. */
        float gain{1.0F};      /**< Linear gain in [0,1]. Zero preserves the layer's phase. */
    };

    /** @brief Nonempty group of equal-duration layers. Playback preparation checks media rate, layout and seekability. */
    struct AdaptiveMusicSegment final {
        AdaptiveMusicSegmentId id;
        std::vector<AdaptiveMusicStem> stems; /**< At most MaximumScheduledAudioCommands synchronized layers. */
    };

    /** @brief A named musical state can share its destination segment with other states. */
    struct AdaptiveMusicState final {
        AdaptiveMusicStateId id;
        AdaptiveMusicSegmentId segment;
    };

    /** @brief Finite closed domain for one scalar input supplied by the orchestrator. */
    struct AdaptiveMusicParameter final {
        AudioParameterId id;
        float minimum{};
        float maximum{1.0F};
        float defaultValue{};
    };

    /** @brief Inclusive interval contained in the referenced parameter's domain. */
    struct AdaptiveMusicCondition final {
        AudioParameterId id;
        float minimum{};
        float maximum{1.0F};
    };

    /** @brief Authored transport policy for an explicitly requested state pair. */
    struct AdaptiveMusicRule final {
        AdaptiveMusicRuleId id;
        AdaptiveMusicStateId from;
        AdaptiveMusicStateId to;
        AudioMusicTarget target; /**< Quantization and eligible entry point for the destination segment. */
        AudioMusicFallback fallback{};
        std::uint64_t prefetchFrames{};
        std::uint16_t priority{};                       /**< Higher wins. Lower stable rule ID breaks ties. */
        std::vector<AdaptiveMusicCondition> conditions; /**< All must match. One interval per parameter. Empty matches unconditionally. */
        std::uint16_t weight{1};                        /**< Positive integer tickets for optional horizontal resequencing. */
        std::uint64_t cooldownTicks{};                  /**< Minimum orchestrator ticks between selections of this rule. */
    };

    /**
     * @brief Authored musical data only. No live clocks, stream handles, callbacks or gameplay conditions.
     *
     * Gameplay or a package owns committed state, parameter values, state choice and submission.
     * The transport owner resolves media, maps score positions and schedules the requested intent.
     * Entry names the authored starting state. Reading this definition never starts playback.
     */
    struct AdaptiveMusicDefinition final {
        AdaptiveMusicDefinitionId id;
        std::uint64_t revision{};
        AdaptiveMusicStateId entry;
        std::vector<AdaptiveMusicState> states;
        std::vector<AdaptiveMusicSegment> segments;
        std::vector<AdaptiveMusicParameter> parameters;
        std::vector<AdaptiveMusicRule> rules;
    };

    /** @brief Explicit orchestration input, scoped to one authored definition revision. */
    struct AdaptiveMusicRequest final {
        AdaptiveMusicDefinitionId definition;
        std::uint64_t revision{};
        AdaptiveMusicStateId from;
        AdaptiveMusicStateId to;
    };

    /** @brief One transient parameter override for a musical request. */
    struct AdaptiveMusicValue final {
        AudioParameterId id;
        float value{};
    };

    /** @brief Validation and selection outcomes. Only Selected carries a musical policy. */
    enum class AdaptiveMusicStatus : std::uint8_t {
        InvalidDefinition,
        LimitExceeded,
        InvalidSegment,
        InvalidStem,
        InvalidState,
        InvalidParameter,
        InvalidRule,
        Valid,
        StaleDefinition,
        InvalidRequest,
        NoMatch,
        Selected
    };

    /** @brief Detached selection for the orchestrator. It reserves no boundary and grants no playback authority. */
    struct AdaptiveMusicSelection final {
        AdaptiveMusicStatus status{};
        AdaptiveMusicRuleId rule{};
        AdaptiveMusicSegmentId segment{};
        AudioMusicTarget target{};
        AudioMusicFallback fallback{};
        std::uint64_t prefetchFrames{};
        bool operator==(const AdaptiveMusicSelection &) const = default;
    };

    /** @brief Check all authored IDs, references, limits, layer durations and transport policies off the callback.
     * @param definition Complete candidate, borrowed only during validation.
     * @return Valid or a typed rejection. Resource resolution remains a separate preparation step.
     */
    [[nodiscard]] AdaptiveMusicStatus ValidateAdaptiveMusicDefinition(const AdaptiveMusicDefinition &definition) noexcept;

    /** @brief Pure off-callback lookup for use by a gameplay or package orchestrator.
     * @param definition Complete authored candidate.
     * @param request Exact definition revision and externally selected source and destination.
     * @param values Unique in-range overrides. Missing values use the authored defaults.
     * @return Highest-priority matching policy, independent of authoring order, or a typed rejection.
     * No alternative destination is inferred. No input is retained or mutated.
     */
    [[nodiscard]] AdaptiveMusicSelection SelectAdaptiveMusicRule(const AdaptiveMusicDefinition &definition,
                                                                 const AdaptiveMusicRequest &request,
                                                                 std::span<const AdaptiveMusicValue> values = {}) noexcept;
}  // namespace Horo::Audio
