#include "Horo/Audio/AdaptiveMusicDefinition.h"

#include "AdaptiveMusicPolicy.h"
#include "AudioMusicValidation.h"

#include <cmath>

namespace Horo::Audio {
    namespace {
        using MusicPolicy::Find;
        using MusicPolicy::InRange;
        using MusicPolicy::Unique;

        /** @brief Check the complete group before any transport stream can be resolved. */
        AdaptiveMusicStatus ValidateSegments(const AdaptiveMusicDefinition &definition) noexcept {
            using enum AdaptiveMusicStatus;
            if (definition.segments.empty() || !Unique(definition.segments))
                return InvalidSegment;
            for (const auto &segment : definition.segments) {
                if (segment.stems.size() > MaximumScheduledAudioCommands)
                    return LimitExceeded;
                if (segment.stems.empty() || !Unique(segment.stems))
                    return InvalidStem;
                std::uint32_t duration{};
                for (const auto &stem : segment.stems) {
                    if (!stem.clip.IsValid() || stem.begin >= stem.end || !(stem.gain >= 0.0F && stem.gain <= 1.0F))
                        return InvalidStem;
                    if (duration != 0 && duration != stem.end - stem.begin)
                        return InvalidStem;
                    duration = stem.end - stem.begin;
                }
            }
            return Valid;
        }

        /** @brief Check endpoints and transport settings alongside the shared parameter contract. */
        bool ValidRule(const AdaptiveMusicDefinition &definition, const AdaptiveMusicRule &rule) noexcept {
            return rule.weight > 0 && Find(definition.states, rule.from) && Find(definition.states, rule.to) &&
                   Detail::ValidMusicTarget(rule.target) && rule.fallback <= AudioMusicFallback::NextBoundary &&
                   MusicPolicy::ValidConditions(definition, rule.conditions);
        }
    }  // namespace

    /** @copydoc ValidateAdaptiveMusicDefinition */
    AdaptiveMusicStatus ValidateAdaptiveMusicDefinition(const AdaptiveMusicDefinition &definition) noexcept {
        using enum AdaptiveMusicStatus;
        if (!definition.id.IsValid() || !definition.revision)
            return InvalidDefinition;
        if (definition.states.size() > MaximumAdaptiveMusicStates || definition.segments.size() > MaximumAdaptiveMusicSegments ||
            definition.parameters.size() > MaximumAdaptiveMusicParameters || definition.rules.size() > MaximumAdaptiveMusicRules)
            return LimitExceeded;
        if (const auto status = ValidateSegments(definition); status != Valid)
            return status;
        if (!Unique(definition.states) || !Find(definition.states, definition.entry))
            return InvalidState;
        for (const auto &state : definition.states)
            if (!Find(definition.segments, state.segment))
                return InvalidState;
        if (!Unique(definition.parameters))
            return InvalidParameter;
        for (const auto &parameter : definition.parameters)
            if (!std::isfinite(parameter.minimum) || !std::isfinite(parameter.maximum) || !InRange(parameter, parameter.defaultValue))
                return InvalidParameter;
        if (!Unique(definition.rules))
            return InvalidRule;
        for (const auto &rule : definition.rules)
            if (!ValidRule(definition, rule))
                return InvalidRule;
        return Valid;
    }

    /** @copydoc SelectAdaptiveMusicRule */
    AdaptiveMusicSelection SelectAdaptiveMusicRule(const AdaptiveMusicDefinition &definition, const AdaptiveMusicRequest &request,
                                                   const std::span<const AdaptiveMusicValue> values) noexcept {
        using enum AdaptiveMusicStatus;
        if (const auto status = ValidateAdaptiveMusicDefinition(definition); status != Valid)
            return {status};
        if (definition.id != request.definition || definition.revision != request.revision)
            return {StaleDefinition};
        const auto *destination = Find(definition.states, request.to);
        if (!destination || !Find(definition.states, request.from) || !MusicPolicy::ValidValues(definition, values))
            return {InvalidRequest};

        const AdaptiveMusicRule *best{};
        for (const auto &rule : definition.rules) {
            if (rule.from != request.from || rule.to != request.to || !MusicPolicy::Matches(definition, rule.conditions, values))
                continue;
            if (MusicPolicy::Preferred(rule, best))
                best = &rule;
        }
        if (!best)
            return {NoMatch};
        return {Selected, best->id, destination->segment, best->target, best->fallback, best->prefetchFrames};
    }
}  // namespace Horo::Audio
