#pragma once

/** @file AdaptiveMusicPolicy.h
 * @brief Shared typed lookups for validated off-callback orchestration definitions.
 */

#include "Horo/Audio/AdaptiveMusicDefinition.h"

#include <algorithm>
#include <cmath>

namespace Horo::Audio::MusicPolicy {
    /** @brief Find an authored record by typed identity, independent of vector order. */
    template <class Rows, class Id> const typename Rows::value_type *Find(const Rows &rows, const Id id) noexcept {
        using Row = typename Rows::value_type;
        const auto match = std::ranges::find(rows, id, &Row::id);
        return match == rows.end() ? nullptr : &*match;
    }

    /** @brief Check bounded collections without building a mutable lookup table. */
    inline bool Unique(const auto &rows) noexcept {
        for (const auto &row : rows)
            if (!row.id.IsValid() || Find(rows, row.id) != &row)
                return false;
        return true;
    }

    /** @brief Accept only finite values inside an admitted parameter interval. */
    inline bool InRange(const AdaptiveMusicParameter &parameter, const float value) noexcept {
        return std::isfinite(value) && parameter.minimum <= value && value <= parameter.maximum;
    }

    /** @brief Validate a bounded, unambiguous set of parameter overrides. */
    inline bool ValidValues(const AdaptiveMusicDefinition &definition, const std::span<const AdaptiveMusicValue> values) noexcept {
        if (values.size() > definition.parameters.size() || !Unique(values))
            return false;
        for (const auto &value : values) {
            const auto *parameter = Find(definition.parameters, value.id);
            if (!parameter || !InRange(*parameter, value.value))
                return false;
        }
        return true;
    }

    /** @brief Require at most one inclusive condition per declared axis. */
    inline bool ValidConditions(const AdaptiveMusicDefinition &definition,
                                const std::span<const AdaptiveMusicCondition> conditions) noexcept {
        if (conditions.size() > definition.parameters.size() || !Unique(conditions))
            return false;
        for (const auto &condition : conditions) {
            const auto *parameter = Find(definition.parameters, condition.id);
            if (!parameter || !InRange(*parameter, condition.minimum) || !InRange(*parameter, condition.maximum) ||
                condition.minimum > condition.maximum)
                return false;
        }
        return true;
    }

    /** @brief Break priority ties by stable identity, independent of authoring order. */
    inline bool Preferred(const AdaptiveMusicRule &candidate, const AdaptiveMusicRule *incumbent) noexcept {
        return !incumbent || candidate.priority > incumbent->priority ||
               (candidate.priority == incumbent->priority && candidate.id < incumbent->id);
    }

    /** @brief Compare validated overrides or their deterministic defaults against every authored interval. */
    inline bool Matches(const AdaptiveMusicDefinition &definition, const std::span<const AdaptiveMusicCondition> conditions,
                        const std::span<const AdaptiveMusicValue> values) noexcept {
        for (const auto &condition : conditions) {
            const auto *supplied = Find(values, condition.id);
            const float value = supplied ? supplied->value : Find(definition.parameters, condition.id)->defaultValue;
            if (value < condition.minimum || value > condition.maximum)
                return false;
        }
        return true;
    }
}  // namespace Horo::Audio::MusicPolicy
