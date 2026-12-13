#include "Horo/AI/PerceptionMemory.h"

#include "Horo/AI/AIErrors.h"
#include "Horo/AI/PerceptionDescriptorRegistry.h"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <tuple>
#include <utility>

namespace Horo::AI {
    namespace {
        /** @brief Checks that a declared capacity fits the bounded memory storage. */
        [[nodiscard]] bool ValidCapacity(const std::size_t capacity) noexcept {
            return capacity > 0 && capacity <= MaximumPerceptionMemoryEntries;
        }

        /** @brief Checks every policy value before admitting fixed-tick memory state. */
        [[nodiscard]] bool ValidPolicy(const PerceptionMemoryPolicy &policy) noexcept {
            return ValidCapacity(policy.listenerMaximumEntries) && ValidCapacity(policy.profileMaximumEntries) &&
                   policy.fixedStep.count() > 0 && std::isfinite(policy.memoryDurationSeconds) && policy.memoryDurationSeconds > 0 &&
                   std::isfinite(policy.decayPerSecond) && policy.decayPerSecond >= 0 && std::isfinite(policy.forgetThreshold) &&
                   policy.forgetThreshold >= 0 && policy.forgetThreshold < 1;
        }

        /** @brief Checks sense-supplied velocity before it enters decision-visible memory. */
        [[nodiscard]] bool ValidVelocity(const std::array<double, 3> &velocity) noexcept {
            return std::ranges::all_of(velocity, [](const double component) {
                return std::isfinite(component);
            });
        }

        /** @brief Rounds linear decay once so compiler contraction cannot change the inclusive forget tick. */
        [[nodiscard]] double DecayedConfidence(const double decayPerSecond, const double ageSeconds) noexcept {
            return std::max(0.0, std::fma(-decayPerSecond, ageSeconds, 1.0));
        }
    }  // namespace

    AIPerceptionMemory::AIPerceptionMemory(const std::uint64_t sceneIncarnation, const AgentHandle agent,
                                           const PerceptionMemoryPolicy &policy, const std::uint64_t initialSimulationTick) noexcept
        : sceneIncarnation_(sceneIncarnation), agent_(agent), policy_(policy), simulationTick_(initialSimulationTick) {}

    /** @copydoc AIPerceptionMemory::Create */
    Result<AIPerceptionMemory> AIPerceptionMemory::Create(const std::uint64_t sceneIncarnation, const AgentHandle agent,
                                                          const PerceptionMemoryPolicy &policy, const std::uint64_t initialSimulationTick) {
        if (sceneIncarnation == 0 || !agent.IsValid() || !ValidPolicy(policy))
            return Result<AIPerceptionMemory>::Failure(MakeError(AIErrors::PerceptionMemoryInvalid));
        return Result<AIPerceptionMemory>::Success(AIPerceptionMemory{sceneIncarnation, agent, policy, initialSimulationTick});
    }

    /** @brief Checks exact source scene and typed stimulus identity. */
    bool AIPerceptionMemory::ValidKey(const PerceptionMemoryKey &key) const noexcept {
        return key.IsValid() && key.source.sceneIncarnation == sceneIncarnation_;
    }

    /** @brief Converts an exact committed-tick difference to simulation seconds only for reporting and decay. */
    double AIPerceptionMemory::AgeSeconds(const std::uint64_t lastSensedTick) const noexcept {
        const auto elapsedTicks = simulationTick_ - lastSensedTick;
        return static_cast<double>(elapsedTicks) * static_cast<double>(policy_.fixedStep.count()) / 1'000'000'000.0;
    }

    /** @brief Removes one record without changing the order of survivors. */
    void AIPerceptionMemory::Erase(const std::size_t index) noexcept {
        for (std::size_t position = index + 1; position < count_; ++position)
            entries_[position - 1] = std::move(entries_[position]);
        --count_;
    }

    /** @copydoc AIPerceptionMemory::AdvanceTo */
    Result<void> AIPerceptionMemory::AdvanceTo(const std::uint64_t simulationTick) {
        if (simulationTick < simulationTick_)
            return Result<void>::Failure(MakeError(AIErrors::PerceptionMemoryTimeInvalid));
        if (simulationTick == simulationTick_)
            return Result<void>::Success();
        simulationTick_ = simulationTick;
        const auto active = std::span{entries_}.first(count_);
        std::size_t kept = 0;
        for (std::size_t index = 0; index < active.size(); ++index) {
            auto &entry = active[index];
            entry.ageSeconds = AgeSeconds(entry.lastSensedTick);
            // A sound is a single committed delivery. Only a fresh delivery can keep hearing active on the next tick.
            if (entry.key.sense == SenseTypeIds::Hearing)
                entry.isCurrentlySensed = false;
            if (!entry.isCurrentlySensed)
                entry.confidence = DecayedConfidence(policy_.decayPerSecond, entry.ageSeconds);
            if (entry.ageSeconds >= policy_.memoryDurationSeconds || entry.confidence <= policy_.forgetThreshold)
                continue;
            if (kept != index)
                active[kept] = std::move(entry);
            ++kept;
        }
        std::ranges::fill(active.subspan(kept), PerceivedStimulus{});
        count_ = kept;
        return Result<void>::Success();
    }

    /** @copydoc AIPerceptionMemory::Observe */
    Result<void> AIPerceptionMemory::Observe(const PerceptionObservation &observation, const std::uint64_t simulationTick) {
        if (observation.key.sense == SenseTypeIds::Team || observation.key.stimulus == StimulusTypeIds::Team ||
            observation.key.sense == SenseTypeIds::Hearing || observation.key.stimulus == StimulusTypeIds::Sound)
            return Result<void>::Failure(MakeError(AIErrors::PerceptionEventUnauthorized));
        return ObserveAdmitted(observation, simulationTick);
    }

    /** @copydoc AIPerceptionMemory::ValidObservation */
    bool AIPerceptionMemory::ValidObservation(const PerceptionObservation &observation) const noexcept {
        if (!ValidKey(observation.key) || !ValidVelocity(observation.velocity))
            return false;
        const bool suppliedProvenance =
            observation.provenance.sceneIncarnation != 0 || observation.provenance.slot != 0 || observation.provenance.generation != 0;
        return !suppliedProvenance || (observation.provenance.IsValid() && observation.provenance.sceneIncarnation == sceneIncarnation_);
    }

    /** @copydoc AIPerceptionMemory::ObserveAdmitted */
    Result<void> AIPerceptionMemory::ObserveAdmitted(const PerceptionObservation &observation, const std::uint64_t simulationTick) {
        if (!ValidObservation(observation))
            return Result<void>::Failure(MakeError(AIErrors::PerceptionMemoryInvalid));
        const PerceptionSourceRef provenance = observation.provenance.IsValid() ? observation.provenance : observation.key.source;
        if (const auto advanced = AdvanceTo(simulationTick); advanced.HasError())
            return advanced;

        for (std::size_t index = 0; index < count_; ++index) {
            auto &entry = entries_[index];
            if (entry.key != observation.key)
                continue;
            entry.lastKnownPosition = observation.position;
            entry.provenance = provenance;
            entry.lastKnownVelocity = observation.velocity;
            entry.lastSensedTick = simulationTick;
            entry.ageSeconds = 0;
            entry.confidence = 1;
            entry.isCurrentlySensed = true;
            return Result<void>::Success();
        }

        EvictFor(observation.key.listener);
        entries_[count_++] = {.key = observation.key,
                              .provenance = provenance,
                              .lastKnownPosition = observation.position,
                              .lastKnownVelocity = observation.velocity,
                              .firstSensedTick = simulationTick,
                              .lastSensedTick = simulationTick};
        return Result<void>::Success();
    }

    /** @copydoc AIPerceptionMemory::EvictFor */
    void AIPerceptionMemory::EvictFor(const PerceptionListenerTypeId listener) noexcept {
        const auto listenerCount =
            static_cast<std::size_t>(std::ranges::count(std::span{entries_}.first(count_), listener, [](const PerceivedStimulus &entry) {
            return entry.key.listener;
        }));
        if (const bool listenerFull = listenerCount >= ListenerCapacity(); listenerFull || count_ == Capacity()) {
            std::size_t victim = count_;
            for (std::size_t index = 0; index < count_; ++index) {
                if (listenerFull && entries_[index].key.listener != listener)
                    continue;
                if (victim == count_ || std::tie(entries_[index].confidence, entries_[index].lastSensedTick) <
                                            std::tie(entries_[victim].confidence, entries_[victim].lastSensedTick))
                    victim = index;
            }
            Erase(victim);
        }
    }

    /** @copydoc AIPerceptionMemory::MarkLost */
    Result<void> AIPerceptionMemory::MarkLost(const PerceptionMemoryKey &key, const std::uint64_t simulationTick) {
        if (!ValidKey(key))
            return Result<void>::Failure(MakeError(AIErrors::PerceptionMemoryInvalid));
        if (const auto advanced = AdvanceTo(simulationTick); advanced.HasError())
            return advanced;
        for (std::size_t index = 0; index < count_; ++index) {
            if (entries_[index].key == key) {
                entries_[index].isCurrentlySensed = false;
                entries_[index].confidence = DecayedConfidence(policy_.decayPerSecond, entries_[index].ageSeconds);
                if (entries_[index].confidence <= policy_.forgetThreshold)
                    Erase(index);
                break;
            }
        }
        return Result<void>::Success();
    }

    /** @copydoc AIPerceptionMemory::ForgetSource */
    Result<void> AIPerceptionMemory::ForgetSource(const PerceptionSourceRef source) {
        if (!source.IsValid() || source.sceneIncarnation != sceneIncarnation_)
            return Result<void>::Failure(MakeError(AIErrors::PerceptionMemoryInvalid));
        ForgetRetiredSources(std::span{&source, 1});
        return Result<void>::Success();
    }

    /** @copydoc AIPerceptionMemory::ForgetRetiredSources */
    void AIPerceptionMemory::ForgetRetiredSources(const std::span<const PerceptionSourceRef> retired) noexcept {
        if (retired.empty())
            return;
        const auto active = std::span{entries_}.first(count_);
        const auto removed = std::ranges::remove_if(active, [retired](const PerceivedStimulus &stimulus) {
            return std::ranges::binary_search(retired, stimulus.key.source) || std::ranges::binary_search(retired, stimulus.provenance);
        });
        count_ -= static_cast<std::size_t>(removed.size());
        std::ranges::fill(removed, PerceivedStimulus{});
    }

    /** @copydoc AIPerceptionMemory::ForgetListener */
    void AIPerceptionMemory::ForgetListener(const PerceptionListenerTypeId listener) noexcept {
        const auto active = std::span{entries_}.first(count_);
        const auto removed = std::ranges::remove_if(active, [listener](const PerceivedStimulus &stimulus) {
            return stimulus.key.listener == listener;
        });
        count_ -= static_cast<std::size_t>(removed.size());
        std::ranges::fill(removed, PerceivedStimulus{});
    }

    /** @brief Removes stale weak references before exposing decision-visible memory. */
    void AIPerceptionMemory::PruneDead(const PerceptionSourceLiveness liveness) {
        for (std::size_t index = 0; index < count_;) {
            const auto &entry = entries_[index];
            if (!liveness.isAlive(liveness.context, entry.key.source) ||
                (entry.provenance != entry.key.source && !liveness.isAlive(liveness.context, entry.provenance)))
                Erase(index);
            else
                ++index;
        }
    }

    /** @copydoc AIPerceptionMemory::Find */
    Result<std::optional<PerceivedStimulus>> AIPerceptionMemory::Find(const PerceptionMemoryKey &key, const std::uint64_t simulationTick,
                                                                      const PerceptionSourceLiveness liveness) {
        if (!ValidKey(key) || liveness.isAlive == nullptr)
            return Result<std::optional<PerceivedStimulus>>::Failure(MakeError(AIErrors::PerceptionMemoryInvalid));
        if (const auto advanced = AdvanceTo(simulationTick); advanced.HasError())
            return Result<std::optional<PerceivedStimulus>>::Failure(advanced.ErrorValue());
        PruneDead(liveness);
        for (std::size_t index = 0; index < count_; ++index) {
            if (entries_[index].key == key)
                return Result<std::optional<PerceivedStimulus>>::Success(entries_[index]);
        }
        return Result<std::optional<PerceivedStimulus>>::Success(std::nullopt);
    }

    /** @copydoc AIPerceptionMemory::Snapshot */
    Result<PerceptionMemorySnapshot> AIPerceptionMemory::Snapshot(const std::uint64_t simulationTick,
                                                                  const PerceptionSourceLiveness liveness) {
        if (liveness.isAlive == nullptr)
            return Result<PerceptionMemorySnapshot>::Failure(MakeError(AIErrors::PerceptionMemoryInvalid));
        if (const auto advanced = AdvanceTo(simulationTick); advanced.HasError())
            return Result<PerceptionMemorySnapshot>::Failure(advanced.ErrorValue());
        PruneDead(liveness);
        PerceptionMemorySnapshot snapshot;
        snapshot.count = count_;
        std::ranges::copy_n(entries_.begin(), count_, snapshot.entries.begin());
        return Result<PerceptionMemorySnapshot>::Success(std::move(snapshot));
    }

    /** @copydoc AIPerceptionMemory::Inspect */
    Result<PerceptionMemorySnapshot> AIPerceptionMemory::Inspect(const std::uint64_t simulationTick,
                                                                 const PerceptionSourceLiveness liveness) const {
        auto detached = *this;
        return detached.Snapshot(simulationTick, liveness);
    }

    /** @copydoc AIPerceptionMemory::ResetAt */
    Result<void> AIPerceptionMemory::ResetAt(const std::uint64_t simulationTick) {
        count_ = 0;
        simulationTick_ = simulationTick;
        return Result<void>::Success();
    }

    /** @copydoc AIPerceptionMemory::Capacity */
    std::size_t AIPerceptionMemory::Capacity() const noexcept {
        return policy_.profileMaximumEntries;
    }

    /** @copydoc AIPerceptionMemory::ListenerCapacity */
    std::size_t AIPerceptionMemory::ListenerCapacity() const noexcept {
        return std::min(policy_.listenerMaximumEntries, policy_.profileMaximumEntries);
    }

    /** @copydoc AIPerceptionMemory::Agent */
    AgentHandle AIPerceptionMemory::Agent() const noexcept {
        return agent_;
    }

    /** @copydoc AIPerceptionMemory::SceneIncarnation */
    std::uint64_t AIPerceptionMemory::SceneIncarnation() const noexcept {
        return sceneIncarnation_;
    }

    /** @copydoc AIPerceptionMemory::DecisionFactsChanged */
    bool AIPerceptionMemory::DecisionFactsChanged(const AIPerceptionMemory &previous,
                                                  const PerceptionListenerTypeId listener) const noexcept {
        const auto selected = [listener](const PerceivedStimulus &stimulus) {
            return stimulus.key.listener == listener;
        };
        auto current = std::span{entries_}.first(count_) | std::views::filter(selected);
        auto before = std::span{previous.entries_}.first(previous.count_) | std::views::filter(selected);
        return !std::ranges::equal(current, before, [](const PerceivedStimulus &left, const PerceivedStimulus &right) {
            return left.key == right.key && left.provenance == right.provenance && left.lastKnownPosition == right.lastKnownPosition &&
                   left.lastKnownVelocity == right.lastKnownVelocity && left.firstSensedTick == right.firstSensedTick &&
                   left.isCurrentlySensed == right.isCurrentlySensed;
        });
    }

    /** @copydoc AIPerceptionMemory::StoredCount */
    std::size_t AIPerceptionMemory::StoredCount() const noexcept {
        return count_;
    }
}  // namespace Horo::AI
