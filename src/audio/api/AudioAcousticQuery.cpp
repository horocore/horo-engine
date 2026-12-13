#include "Horo/Audio/AudioAcousticQuery.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace Horo::Audio {
    namespace {
        /** @brief Resolve a feature without indexing past the fixed capability table. */
        [[nodiscard]] bool IsKnownFeature(const AudioAcousticFeature feature) noexcept {
            return static_cast<std::size_t>(feature) < static_cast<std::size_t>(AudioAcousticFeature::Count);
        }

        /** @brief Restrict a provider's terminal state to this contract version. */
        [[nodiscard]] bool IsKnownResultState(const AudioAcousticResultState state) noexcept {
            using enum AudioAcousticResultState;
            return state == Value || state == Unsupported || state == Unavailable || state == TimedOut || state == Cancelled ||
                   state == Failed;
        }

        /** @brief Translate an admitted non-value terminal result without treating it as a numeric value. */
        [[nodiscard]] AudioAcousticStatus TerminalStatus(const AudioAcousticResultState state) noexcept {
            switch (state) {
                case AudioAcousticResultState::Value:
                    return AudioAcousticStatus::Ok;
                case AudioAcousticResultState::Unsupported:
                    return AudioAcousticStatus::Unsupported;
                case AudioAcousticResultState::Unavailable:
                    return AudioAcousticStatus::ProviderUnavailable;
                case AudioAcousticResultState::TimedOut:
                    return AudioAcousticStatus::TimedOut;
                case AudioAcousticResultState::Cancelled:
                    return AudioAcousticStatus::Cancelled;
                case AudioAcousticResultState::Failed:
                    return AudioAcousticStatus::ProviderFailed;
            }
            return AudioAcousticStatus::InvalidResult;
        }
    }  // namespace

    /** @copydoc ValidateAudioAcousticProviderCapabilities */
    bool ValidateAudioAcousticProviderCapabilities(const AudioAcousticProviderCapabilities &capabilities) noexcept {
        if (capabilities.contractVersion != 1 || !capabilities.provider.IsValid() || capabilities.generation == 0 ||
            capabilities.maximumOutstandingQueries == 0 || capabilities.maximumOutstandingQueries > MaximumAudioAcousticSources ||
            capabilities.minimumUpdateInterval == 0 || capabilities.maximumSmoothingUpdates > MaximumAudioAcousticSmoothingUpdates)
            return false;

        return std::ranges::any_of(capabilities.features, [](const bool supported) {
            return supported;
        });
    }

    /** @copydoc AudioAcousticQueryLedger::AudioAcousticQueryLedger */
    AudioAcousticQueryLedger::AudioAcousticQueryLedger(const AudioRuntimeId owner) noexcept : owner_(owner) {}

    /** @copydoc AudioAcousticQueryLedger::ConfigureProvider */
    AudioAcousticStatus AudioAcousticQueryLedger::ConfigureProvider(const AudioAcousticProviderCapabilities &capabilities) noexcept {
        using enum AudioAcousticStatus;
        if (!ValidateAudioAcousticProviderCapabilities(capabilities))
            return InvalidCapabilities;
        if (provider_.provider.IsValid() && provider_.provider == capabilities.provider) {
            if (capabilities.generation < provider_.generation)
                return ProviderStale;
            if (capabilities.generation == provider_.generation)
                return capabilities == provider_ ? Ok : ProviderStale;
        }

        CancelPending();
        providerChanged_ = lastUpdate_ != 0;
        provider_ = capabilities;
        return Ok;
    }

    /** @copydoc AudioAcousticQueryLedger::CancelPending */
    void AudioAcousticQueryLedger::CancelPending() noexcept {
        for (SourceSlot &slot : sources_) {
            slot.pending = false;
            slot.pendingQuery = {};
        }
        outstanding_ = 0;
    }

    /** @copydoc AudioAcousticQueryLedger::BindSource */
    AudioAcousticStatus AudioAcousticQueryLedger::BindSource(const AudioAcousticSourceHandle source) noexcept {
        using enum AudioAcousticStatus;
        SourceSlot *const slot = FindSlot(source);
        if (slot == nullptr)
            return InvalidSource;
        if (source.generation < slot->source.generation || (source.generation == slot->source.generation && !slot->active))
            return SourceStale;
        if (source.generation == slot->source.generation)
            return Ok;

        if (slot->pending)
            --outstanding_;
        slot->source = source;
        slot->pendingQuery = {};
        slot->lastIssuedUpdate = 0;
        slot->values = {};
        slot->active = true;
        slot->pending = false;
        return Ok;
    }

    /** @copydoc AudioAcousticQueryLedger::RetireSource */
    AudioAcousticStatus AudioAcousticQueryLedger::RetireSource(const AudioAcousticSourceHandle source) noexcept {
        using enum AudioAcousticStatus;
        SourceSlot *const slot = FindSlot(source);
        if (slot == nullptr)
            return InvalidSource;
        if (!slot->active || slot->source != source)
            return SourceStale;

        if (slot->pending)
            --outstanding_;
        slot->active = false;
        slot->values = {};
        slot->pending = false;
        slot->pendingQuery = {};
        return Ok;
    }

    /** @copydoc AudioAcousticQueryLedger::BeginQuery */
    AudioAcousticQueryOutcome AudioAcousticQueryLedger::BeginQuery(const AudioAcousticQueryInput &input) noexcept {
        if (lastUpdate_ != 0)
            return {AudioAcousticStatus::ModeMismatch, {}};
        return Issue(input, {});
    }

    /** @copydoc AudioAcousticQueryLedger::Issue */
    AudioAcousticQueryOutcome AudioAcousticQueryLedger::Issue(const AudioAcousticQueryInput &input,
                                                              const AudioAcousticBudget &budget) noexcept {
        using enum AudioAcousticStatus;
        if (!provider_.provider.IsValid())
            return {ProviderUnavailable, {}};
        SourceSlot *const slot = FindSlot(input.source);
        if (slot == nullptr)
            return {InvalidSource, {}};
        if (!slot->active || slot->source != input.source)
            return {SourceStale, {}};
        if (!input.listener.IsValid() || input.listener.owner != owner_ || !Math::IsFinite(input.sourcePosition) ||
            !Math::IsFinite(input.listenerPosition) || input.controlUpdate == 0 || !IsKnownFeature(input.feature))
            return {InvalidQuery, {}};
        if (!provider_.features[static_cast<std::size_t>(input.feature)])
            return {Unsupported, {}};
        if (input.smoothingUpdates > provider_.maximumSmoothingUpdates)
            return {InvalidQuery, {}};
        if (slot->pending)
            return {QueryPending, {}};
        const auto cadence = std::max(provider_.minimumUpdateInterval, budget.minimumUpdateInterval);
        if (slot->lastIssuedUpdate != 0 &&
            (input.controlUpdate <= slot->lastIssuedUpdate || input.controlUpdate - slot->lastIssuedUpdate < cadence))
            return {TooFrequent, {}};
        if (outstanding_ >= provider_.maximumOutstandingQueries)
            return {CapacityExceeded, {}};
        if (outstanding_ >= budget.maximumQueriesPerUpdate)
            return {BudgetExceeded, {}};
        if (nextSequence_ == 0)
            return {SequenceExhausted, {}};

        AudioAcousticQuery query{{owner_, nextSequence_}, provider_.provider, provider_.generation, input};
        ++nextSequence_;  // Wraps only after issuing the maximum sequence; zero permanently disables further queries.
        slot->pendingQuery = query;
        slot->pending = true;
        slot->lastIssuedUpdate = input.controlUpdate;
        ++outstanding_;
        return {Ok, query};
    }

    /** @copydoc AudioAcousticQueryLedger::AcceptResult */
    AudioAcousticApplyOutcome AudioAcousticQueryLedger::AcceptResult(const AudioAcousticResult &result) noexcept {
        if (lastUpdate_ != 0)
            return {AudioAcousticStatus::ModeMismatch, {}};
        return Consume(result);
    }

    /** @copydoc AudioAcousticQueryLedger::Consume */
    AudioAcousticApplyOutcome AudioAcousticQueryLedger::Consume(const AudioAcousticResult &result) noexcept {
        using enum AudioAcousticStatus;
        if (!result.query.IsValid() || result.query.owner != owner_ || !result.provider.IsValid() || result.providerGeneration == 0 ||
            !result.source.IsValid() || !result.listener.IsValid() || !IsKnownFeature(result.feature) ||
            !IsKnownResultState(result.state) || !std::isfinite(result.value) ||
            (result.state == AudioAcousticResultState::Value ? (result.value < 0.0F || result.value > 1.0F) : result.value != 0.0F))
            return {InvalidResult, {}};
        if (result.provider != provider_.provider || result.providerGeneration != provider_.generation)
            return {ProviderStale, {}};

        SourceSlot *const slot = FindSlot(result.source);
        if (slot == nullptr)
            return {InvalidSource, {}};
        if (!slot->active || slot->source != result.source)
            return {SourceStale, {}};
        if (!slot->pending || slot->pendingQuery.id != result.query)
            return {QueryStale, {}};
        const AudioAcousticQuery &pending = slot->pendingQuery;
        if (pending.input.listener != result.listener || pending.input.feature != result.feature)
            return {InvalidResult, {}};

        AudioAcousticAppliedValue applied;
        if (result.state == AudioAcousticResultState::Value)
            applied = {result.source, result.listener, result.feature, result.value, pending.input.smoothingUpdates};
        slot->pending = false;
        slot->pendingQuery = {};
        --outstanding_;
        return {TerminalStatus(result.state), applied};
    }

    /** @copydoc AudioAcousticQueryLedger::FindSlot */
    AudioAcousticQueryLedger::SourceSlot *AudioAcousticQueryLedger::FindSlot(const AudioAcousticSourceHandle source) noexcept {
        if (!owner_.IsValid() || !source.IsValid() || source.owner != owner_ || source.slot > MaximumAudioAcousticSources)
            return nullptr;
        return &sources_[source.slot - 1];
    }

    /** @copydoc AudioAcousticQueryLedger::ValidateUpdate */
    AudioAcousticStatus AudioAcousticQueryLedger::ValidateUpdate(const AudioAcousticUpdate &update) const noexcept {
        using enum AudioAcousticStatus;
        if (lastUpdate_ == 0 && nextSequence_ != 1)
            return ModeMismatch;
        if (!provider_.provider.IsValid())
            return ProviderUnavailable;
        const auto &budget = update.budget;
        if (budget.maximumQueriesPerUpdate > sources_.size() || budget.minimumUpdateInterval == 0 ||
            budget.maximumValueAgeUpdates == 0 || budget.fallbackSmoothingUpdates == 0 ||
            budget.fallbackSmoothingUpdates > MaximumAudioAcousticSmoothingUpdates)
            return InvalidCapabilities;
        if (update.controlUpdate <= lastUpdate_ || update.elapsedMilliseconds < lastMilliseconds_ ||
            !update.listener.IsValid() || update.listener.owner != owner_ ||
            update.candidates.size() > sources_.size() || update.results.size() > sources_.size())
            return InvalidQuery;

        std::array<bool, MaximumAudioAcousticSources> seen{};
        for (const auto &candidate : update.candidates) {
            const auto &input = candidate.input;
            if (candidate.priority > MaximumAudioPriority || input.listener != update.listener ||
                input.controlUpdate != update.controlUpdate)
                return InvalidQuery;
            if (input.source.slot == 0 || input.source.slot > sources_.size())
                return InvalidSource;
            if (seen[input.source.slot - 1])
                return InvalidQuery;
            seen[input.source.slot - 1] = true;
        }
        return Ok;
    }

    /** @copydoc AudioAcousticQueryLedger::Expire */
    void AudioAcousticQueryLedger::Expire(SourceSlot &slot, const AudioAcousticFeature feature, const AudioAcousticStatus reason,
                                           const AudioAcousticUpdate &update, AudioAcousticReport &report) noexcept {
        auto &stamp = slot.values[static_cast<std::size_t>(feature)];
        if (stamp.update == 0)
            return;
        const auto age = update.elapsedMilliseconds - stamp.milliseconds;
        report.oldestValueAgeMilliseconds = std::max(report.oldestValueAgeMilliseconds, age);
        const AudioAcousticAppliedValue neutral{slot.source, update.listener, feature, 0.0F, update.budget.fallbackSmoothingUpdates};
        report.fallbacks[report.fallbackCount++] = {neutral, reason, age};
        stamp = {};
    }

    /** @copydoc AudioAcousticQueryLedger::Timeout */
    void AudioAcousticQueryLedger::Timeout(SourceSlot &slot, const AudioAcousticQueryId id, const AudioAcousticFeature feature,
                                            const AudioAcousticUpdate &update, AudioAcousticReport &report) noexcept {
        report.timedOut[report.timedOutCount++] = id;
        report.deadlineAgeMilliseconds = update.elapsedMilliseconds - lastMilliseconds_;
        if (deadlineMisses_ != std::numeric_limits<std::uint64_t>::max())
            ++deadlineMisses_;
        Expire(slot, feature, AudioAcousticStatus::TimedOut, update, report);
    }

    /** @copydoc AudioAcousticQueryLedger::ExpirePending */
    void AudioAcousticQueryLedger::ExpirePending(const AudioAcousticUpdate &update, AudioAcousticReport &report) noexcept {
        for (auto &slot : sources_) {
            if (!slot.pending)
                continue;
            Timeout(slot, slot.pendingQuery.id, slot.pendingQuery.input.feature, update, report);
            slot.pending = false;
            slot.pendingQuery = {};
        }
        outstanding_ = 0;
    }

    /** @copydoc AudioAcousticQueryLedger::Settle */
    void AudioAcousticQueryLedger::Settle(const AudioAcousticUpdate &update, AudioAcousticReport &report) noexcept {
        using enum AudioAcousticStatus;
        if (listener_ != update.listener) {
            CancelPending();
            for (auto &slot : sources_)
                slot.values = {};
            listener_ = update.listener;
        }
        if (update.controlUpdate - lastUpdate_ > 1)
            ExpirePending(update, report);

        for (std::size_t i = 0; i < update.results.size(); ++i) {
            const auto &result = update.results[i];
            auto &outcome = report.results[i];
            outcome = Consume(result);
            if (outcome.status == Ok) {
                auto &slot = sources_[result.source.slot - 1];
                slot.values[static_cast<std::size_t>(result.feature)] = {lastUpdate_, lastMilliseconds_};
            } else if (outcome.status == TimedOut) {
                Timeout(sources_[result.source.slot - 1], result.query, result.feature, update, report);
            }
        }
        ExpirePending(update, report);

        CheckAges(update, report);
    }

    /** @copydoc AudioAcousticQueryLedger::CheckAges */
    void AudioAcousticQueryLedger::CheckAges(const AudioAcousticUpdate &update, AudioAcousticReport &report) noexcept {
        using enum AudioAcousticStatus;
        for (auto &slot : sources_) {
            for (std::size_t i = 0; i < slot.values.size(); ++i) {
                const auto &stamp = slot.values[i];
                if (stamp.update == 0)
                    continue;
                if (providerChanged_ || update.controlUpdate - stamp.update > update.budget.maximumValueAgeUpdates)
                    Expire(slot, static_cast<AudioAcousticFeature>(i), providerChanged_ ? ProviderStale : ValueExpired, update, report);
                else
                    report.oldestValueAgeMilliseconds = std::max(report.oldestValueAgeMilliseconds,
                                                                 update.elapsedMilliseconds - stamp.milliseconds);
            }
        }
        providerChanged_ = false;
    }

    /** @copydoc AudioAcousticQueryLedger::Advance */
    AudioAcousticStatus AudioAcousticQueryLedger::Advance(const AudioAcousticUpdate &update, AudioAcousticReport &report) noexcept {
        using enum AudioAcousticStatus;
        if (const auto status = ValidateUpdate(update); status != Ok)
            return status;
        report = {};
        Settle(update, report);
        lastUpdate_ = update.controlUpdate;
        lastMilliseconds_ = update.elapsedMilliseconds;

        std::array<std::size_t, MaximumAudioAcousticSources> indices{};
        auto order = std::span(indices).first(update.candidates.size());
        std::iota(order.begin(), order.end(), 0U);
        std::ranges::sort(order, [&](const std::size_t a, const std::size_t b) {
            const auto &left = update.candidates[a];
            const auto &right = update.candidates[b];
            if (left.priority != right.priority)
                return left.priority > right.priority;
            const auto x = left.input.source.slot;
            const auto y = right.input.source.slot;
            const auto priorX = sources_[x - 1].lastIssuedUpdate;
            const auto priorY = sources_[y - 1].lastIssuedUpdate;
            return priorX == priorY ? x < y : priorX < priorY;
        });
        for (const auto index : order) {
            auto &decision = report.queries[index];
            decision = Issue(update.candidates[index].input, update.budget);
            if (decision.status == BudgetExceeded || decision.status == CapacityExceeded)
                ++report.budgetDrops;
        }
        report.activeQueries = outstanding_;
        report.deadlineMisses = deadlineMisses_;
        return Ok;
    }
}  // namespace Horo::Audio
