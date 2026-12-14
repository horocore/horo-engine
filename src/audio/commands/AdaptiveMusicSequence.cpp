#include "Horo/Audio/AdaptiveMusicSequence.h"

#include "AdaptiveMusicPolicy.h"
#include "AudioMusicValidation.h"

#include <algorithm>

namespace Horo::Audio {
    namespace {
        using Status = AdaptiveMusicSequenceStatus;

        /** @brief Traverse only validated edges. A reachable cycle is legal, a disconnected cycle is not. */
        bool Reachable(const AdaptiveMusicDefinition &definition, const AdaptiveMusicStateId current) noexcept {
            std::array<AdaptiveMusicStateId, MaximumAdaptiveMusicStates> reached{definition.entry};
            std::size_t count = 1;
            for (std::size_t head = 0; head < count; ++head) {
                for (const auto &rule : definition.rules) {
                    if (rule.from != reached[head])
                        continue;
                    const auto visited = std::span{reached}.first(count);
                    if (std::ranges::find(visited, rule.to) == visited.end())
                        reached[count++] = rule.to;
                }
            }
            return count == definition.states.size() && MusicPolicy::Find(definition.states, current);
        }

        /** @brief Validate the full graph and current host snapshot before looking up candidates. */
        Status Validate(const AdaptiveMusicDefinition &definition, const AdaptiveMusicStateId current,
                        const std::span<const AudioMusicTarget> compatible, const std::span<const AdaptiveMusicValue> values) noexcept {
            if (ValidateAdaptiveMusicDefinition(definition) != AdaptiveMusicStatus::Valid ||
                std::ranges::any_of(definition.rules, [](const auto &rule) {
                return !rule.weight;
            }))
                return Status::InvalidGraph;
            if (!Reachable(definition, current))
                return Status::Unreachable;
            if (compatible.size() > MaximumAudioMusicBoundaries || !std::ranges::all_of(compatible, Detail::ValidMusicTarget) ||
                !MusicPolicy::ValidValues(definition, values))
                return Status::InvalidInput;
            return Status::Selected;
        }

        /** @brief Apply explicit-pair rule precedence before transport filtering. Never silently downgrade a priority. */
        const AdaptiveMusicRule *Winner(const AdaptiveMusicDefinition &definition, const AdaptiveMusicStateId from,
                                        const AdaptiveMusicStateId to, const std::span<const AdaptiveMusicValue> values) noexcept {
            const AdaptiveMusicRule *best{};
            for (const auto &rule : definition.rules)
                if (rule.from == from && rule.to == to && MusicPolicy::Preferred(rule, best) &&
                    MusicPolicy::Matches(definition, rule.conditions, values))
                    best = &rule;
            return best;
        }

        /** @brief Use standardized engine words and unbiased rejection instead of implementation-dependent distributions. */
        const AdaptiveMusicRule *Choose(const std::span<const AdaptiveMusicRule *> choices, std::mt19937 &random) noexcept {
            if (choices.size() == 1)
                return choices.front();
            std::ranges::sort(choices, {}, &AdaptiveMusicRule::id);
            std::uint32_t total{};
            for (const auto *rule : choices)
                total += rule->weight;
            const auto threshold = (0U - total) % total;
            for (unsigned attempt = 0; attempt < 16; ++attempt) {
                auto word = static_cast<std::uint32_t>(random());
                if (word < threshold)
                    continue;
                word %= total;
                for (const auto *rule : choices) {
                    if (word < rule->weight)
                        return rule;
                    word -= rule->weight;
                }
            }
            return nullptr;
        }
    }  // namespace

    /** @copydoc AdaptiveMusicSequence::AdaptiveMusicSequence */
    AdaptiveMusicSequence::AdaptiveMusicSequence(const AdaptiveMusicDefinition &definition, const std::uint32_t seed) noexcept
        : definition_(definition.id), revision_(definition.revision), current_(definition.entry), random_(seed) {}

    /** @copydoc AdaptiveMusicSequence::Advance */
    AdaptiveMusicStep AdaptiveMusicSequence::Advance(const AdaptiveMusicDefinition &definition, const std::uint64_t tick,
                                                     const std::span<const AudioMusicTarget> compatible,
                                                     const std::span<const AdaptiveMusicValue> values) noexcept {
        if (definition.id != definition_ || definition.revision != revision_ || tick < lastTick_)
            return {Status::Stale};
        if (const auto status = Validate(definition, current_, compatible, values); status != Status::Selected)
            return {status};
        if (std::ranges::find(definition.rules, current_, &AdaptiveMusicRule::from) == definition.rules.end())
            return {Status::Terminal};

        std::array<const AdaptiveMusicRule *, MaximumAdaptiveMusicStates> choices{};
        std::size_t count{};
        for (const auto &state : definition.states) {
            const auto *rule = Winner(definition, current_, state.id, values);
            if (!rule || std::ranges::find(compatible, rule->target) == compatible.end())
                continue;
            const auto used = std::ranges::find(history_, rule->id, &Usage::rule);
            if (used == history_.end() || tick - used->tick >= rule->cooldownTicks)
                choices[count++] = rule;
        }
        if (!count)
            return {Status::Blocked};
        auto candidate = random_;
        const auto *rule = Choose(std::span{choices}.first(count), candidate);
        if (!rule)
            return {Status::Blocked};
        auto slot = std::ranges::find(history_, rule->id, &Usage::rule);
        if (slot == history_.end())
            slot = std::ranges::find(history_, AdaptiveMusicRuleId{}, &Usage::rule);
        if (slot == history_.end())
            return {Status::InvalidGraph};
        *slot = {rule->id, tick};
        random_ = candidate;
        current_ = rule->to;
        lastTick_ = tick;
        const auto segment = MusicPolicy::Find(definition.states, current_)->segment;
        return {Status::Selected,
                current_,
                {AdaptiveMusicStatus::Selected, rule->id, segment, rule->target, rule->fallback, rule->prefetchFrames}};
    }
}  // namespace Horo::Audio
