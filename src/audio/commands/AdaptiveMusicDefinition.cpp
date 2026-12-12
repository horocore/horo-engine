#include "Horo/Audio/AdaptiveMusicDefinition.h"

#include "AudioMusicValidation.h"

#include <algorithm>
#include <cmath>

namespace Horo::Audio {
    namespace {
        /** @brief Find an authored record by typed identity, independent of vector order. */
        template <class Rows, class Id> const typename Rows::value_type *Find(const Rows &rows, const Id id) noexcept {
            using Row = typename Rows::value_type;
            const auto match = std::ranges::find(rows, id, &Row::id);
            return match == rows.end() ? nullptr : &*match;
        }

        /** @brief Check bounded collections without building a mutable lookup table. */
        bool Unique(const auto &rows) noexcept {
            for (const auto &row : rows)
                if (!row.id.IsValid() || Find(rows, row.id) != &row)
                    return false;
            return true;
        }

        /** @brief Accept only finite values inside an admitted parameter interval. */
        bool InRange(const AdaptiveMusicParameter &parameter, const float value) noexcept {
            return std::isfinite(value) && parameter.minimum <= value && value <= parameter.maximum;
        }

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

        /** @brief Check endpoint references, quantization and all conjunctive condition bands. */
        bool ValidRule(const AdaptiveMusicDefinition &definition, const AdaptiveMusicRule &rule) noexcept {
            if (!Find(definition.states, rule.from) || !Find(definition.states, rule.to) || !Detail::ValidMusicTarget(rule.target) ||
                rule.fallback > AudioMusicFallback::NextBoundary || rule.conditions.size() > definition.parameters.size() ||
                !Unique(rule.conditions))
                return false;
            for (const auto &condition : rule.conditions) {
                const auto *parameter = Find(definition.parameters, condition.id);
                if (!parameter || !InRange(*parameter, condition.minimum) || !InRange(*parameter, condition.maximum) ||
                    condition.minimum > condition.maximum)
                    return false;
            }
            return true;
        }

        /** @brief Compare the supplied snapshot or its deterministic defaults against every authored interval. */
        bool Matches(const AdaptiveMusicDefinition &definition, const AdaptiveMusicRule &rule,
                     const std::span<const AdaptiveMusicValue> values) noexcept {
            for (const auto &condition : rule.conditions) {
                const auto *supplied = Find(values, condition.id);
                const float value = supplied ? supplied->value : Find(definition.parameters, condition.id)->defaultValue;
                if (value < condition.minimum || value > condition.maximum)
                    return false;
            }
            return true;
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
        if (!destination || !Find(definition.states, request.from) || values.size() > definition.parameters.size() || !Unique(values))
            return {InvalidRequest};
        for (const auto &value : values) {
            const auto *parameter = Find(definition.parameters, value.id);
            if (!parameter || !InRange(*parameter, value.value))
                return {InvalidRequest};
        }

        const AdaptiveMusicRule *best{};
        for (const auto &rule : definition.rules) {
            if (rule.from != request.from || rule.to != request.to || !Matches(definition, rule, values))
                continue;
            if (!best || rule.priority > best->priority || (rule.priority == best->priority && rule.id < best->id))
                best = &rule;
        }
        if (!best)
            return {NoMatch};
        return {Selected, best->id, destination->segment, best->target, best->fallback, best->prefetchFrames};
    }
}  // namespace Horo::Audio
