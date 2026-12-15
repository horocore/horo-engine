#include "Horo/Audio/AudioRaycastOcclusion.h"

#include <algorithm>
#include <cmath>

namespace Horo::Audio {
    namespace {
        /** @brief Avoid asking the physics adapter to normalize a zero-length segment. */
        bool Coincident(const AudioAcousticQueryInput &input) noexcept {
            const auto &a = input.sourcePosition;
            const auto &b = input.listenerPosition;
            return a.x == b.x && a.y == b.y && a.z == b.z;
        }

        /** @brief A missing, foreign, malformed or misplaced hit is never evidence of a clear path. */
        AudioAcousticResult Convert(const AudioAcousticQuery &query, const AudioRaycastHit &hit) noexcept {
            const bool blocked = hit.state == AudioRaycastState::Blocked;
            const bool validMaterial = !hit.material || (blocked && hit.material->asset.IsValid() && hit.material->assetGeneration);
            const bool valid = hit.query == query.id && (blocked || hit.state == AudioRaycastState::Clear) && validMaterial;
            return {query.id,
                    query.provider,
                    query.providerGeneration,
                    query.input.source,
                    query.input.listener,
                    AudioAcousticFeature::Occlusion,
                    valid ? AudioAcousticResultState::Value : AudioAcousticResultState::TimedOut,
                    valid && blocked ? 1.0F : 0.0F};
        }
    }  // namespace

    /** @copydoc AudioRaycastOcclusion::AudioRaycastOcclusion */
    AudioRaycastOcclusion::AudioRaycastOcclusion(const AudioRuntimeId owner, const float blockedGain) noexcept
        : blockedGain_(blockedGain), ledger_(owner) {}

    /** @copydoc AudioRaycastOcclusion::ConfigureProvider */
    AudioAcousticStatus AudioRaycastOcclusion::ConfigureProvider(const AudioAcousticProviderCapabilities &capabilities) noexcept {
        using enum AudioAcousticStatus;
        if (std::this_thread::get_id() != ownerThread_ || querying_)
            return ModeMismatch;
        if (!capabilities.features[static_cast<std::size_t>(AudioAcousticFeature::Occlusion)] || !std::isfinite(blockedGain_) ||
            blockedGain_ < 0 || blockedGain_ > 1)
            return InvalidCapabilities;
        const auto status = ledger_.ConfigureProvider(capabilities);
        if (status == Ok && provider_ != capabilities) {
            provider_ = capabilities;
            for (auto &ramp : ramps_) {
                ramp.value.hit = {};
                ramp.value.ray = {};
                ramp.value.ageUpdates = 0;
                ramp.value.reason = ProviderStale;
            }
            dispatched_ = true;
            count_ = 0;
        }
        return status;
    }

    /** @copydoc AudioRaycastOcclusion::Forget */
    void AudioRaycastOcclusion::Forget(const std::uint32_t slot, const std::uint32_t keepGeneration) noexcept {
        auto &ramp = ramps_[slot - 1];
        if (ramp.source.generation != keepGeneration)
            ramp = {};
        for (std::size_t i = 0; i < count_; ++i) {
            const auto source = rays_[i].input.source;
            if (source.slot == slot && source.generation != keepGeneration) {
                for (std::size_t j = i + 1; j < count_; ++j) {
                    rays_[j - 1] = rays_[j];
                    hits_[j - 1] = hits_[j];
                }
                --count_;
                break;
            }
        }
    }

    /** @copydoc AudioRaycastOcclusion::BindSource */
    AudioAcousticStatus AudioRaycastOcclusion::BindSource(const AudioAcousticSourceHandle source) noexcept {
        if (std::this_thread::get_id() != ownerThread_ || querying_)
            return AudioAcousticStatus::ModeMismatch;
        const auto status = ledger_.BindSource(source);
        if (status == AudioAcousticStatus::Ok)
            Forget(source.slot, source.generation);
        return status;
    }

    /** @copydoc AudioRaycastOcclusion::RetireSource */
    AudioAcousticStatus AudioRaycastOcclusion::RetireSource(const AudioAcousticSourceHandle source) noexcept {
        if (std::this_thread::get_id() != ownerThread_ || querying_)
            return AudioAcousticStatus::ModeMismatch;
        const auto status = ledger_.RetireSource(source);
        if (status == AudioAcousticStatus::Ok)
            Forget(source.slot, 0);
        return status;
    }

    /** @copydoc AudioRaycastOcclusion::Ramp::Step */
    void AudioRaycastOcclusion::Ramp::Step(const std::uint64_t updates) noexcept {
        auto &remaining = value.remainingUpdates;
        if (!remaining || !updates)
            return;
        if (updates >= remaining) {
            value.occlusion = target;
            remaining = 0;
        } else {
            value.occlusion = std::lerp(value.occlusion, target, static_cast<float>(updates) / static_cast<float>(remaining));
            remaining -= static_cast<std::uint32_t>(updates);
        }
    }

    /** @copydoc AudioRaycastOcclusion::Ramp::Set */
    void AudioRaycastOcclusion::Ramp::Set(const AudioAcousticAppliedValue &applied, const AudioRaycastHit &hit) noexcept {
        source = applied.source;
        value.hit = hit;
        if (target != applied.value || applied.smoothingUpdates < value.remainingUpdates) {
            target = applied.value;
            value.remainingUpdates = applied.smoothingUpdates;
            if (value.remainingUpdates == 0)
                value.occlusion = target;
        }
    }

    /** @copydoc AudioRaycastOcclusion::Smooth */
    void AudioRaycastOcclusion::Smooth(const AudioAcousticReport &report, const std::uint64_t elapsed) noexcept {
        // A missing update may retire a partially applied target. Never catch up toward an expired obstruction.
        for (const auto &fallback : std::span(report.fallbacks).first(report.fallbackCount)) {
            auto &ramp = ramps_[fallback.target.source.slot - 1];
            ramp.Set(fallback.target, {});
            ramp.value.ray = {};
            ramp.value.reason = fallback.reason;
        }
        for (auto &ramp : ramps_)
            ramp.Step(elapsed - 1);
        for (std::size_t i = 0; i < count_; ++i) {
            const auto &outcome = report.results[i];
            if (outcome.status == AudioAcousticStatus::Ok) {
                auto &ramp = ramps_[outcome.applied.source.slot - 1];
                ramp.Set(outcome.applied, hits_[i]);
                ramp.value.ray = rays_[i];
                ramp.value.reason = AudioAcousticStatus::Ok;
            }
        }
        for (auto &ramp : ramps_) {
            ramp.Step(1);
            const auto &ray = ramp.value.ray;
            ramp.value.ageUpdates = ray.id.IsValid() ? update_ + elapsed - ray.input.controlUpdate : 0;
            ramp.value.gain = std::lerp(1.0F, blockedGain_, ramp.value.occlusion);
        }
    }

    /** @copydoc AudioRaycastOcclusion::Prepare */
    void AudioRaycastOcclusion::Prepare(const std::span<const AudioAcousticQueryOutcome> decisions) noexcept {
        count_ = 0;
        for (const auto &decision : decisions)
            if (decision.status == AudioAcousticStatus::Ok)
                rays_[count_++] = decision.query;
        std::ranges::sort(std::span(rays_).first(count_), {}, &AudioAcousticQuery::id);
        for (std::size_t i = 0; i < count_; ++i) {
            hits_[i] = {};
            if (Coincident(rays_[i].input))
                hits_[i] = {rays_[i].id, AudioRaycastState::Clear, {}};
        }
        dispatched_ = false;
    }

    /** @copydoc AudioRaycastOcclusion::Advance */
    AudioAcousticStatus AudioRaycastOcclusion::Advance(const AudioAcousticUpdate &update, AudioAcousticReport &report) noexcept {
        using enum AudioAcousticStatus;
        if (std::this_thread::get_id() != ownerThread_ || querying_)
            return ModeMismatch;
        if (!update.results.empty() || update.candidates.size() > MaximumAudioAcousticSources)
            return InvalidQuery;
        for (const auto &candidate : update.candidates)
            if (candidate.input.feature != AudioAcousticFeature::Occlusion)
                return Unsupported;
        auto batch = update;
        for (std::size_t i = 0; i < count_; ++i)
            results_[i] = Convert(rays_[i], hits_[i]);
        batch.results = std::span(results_).first(count_);
        if (const auto status = ledger_.Advance(batch, report); status != Ok)
            return status;
        if (listener_ != update.listener)
            ramps_ = {};
        listener_ = update.listener;
        Smooth(report, update.controlUpdate - update_);
        update_ = update.controlUpdate;
        Prepare(std::span(report.queries).first(update.candidates.size()));
        return Ok;
    }

    /** @copydoc AudioRaycastOcclusion::QueryPhysics */
    AudioAcousticStatus AudioRaycastOcclusion::QueryPhysics(IAudioOcclusionQueryPhase &phase) noexcept {
        using enum AudioAcousticStatus;
        if (std::this_thread::get_id() != ownerThread_ || querying_)
            return ModeMismatch;
        if (dispatched_)
            return QueryStale;
        std::array<AudioAcousticQuery, MaximumAudioAcousticSources> segments{};
        std::array<AudioRaycastHit, MaximumAudioAcousticSources> responses{};
        std::size_t size{};
        for (std::size_t i = 0; i < count_; ++i)
            if (!Coincident(rays_[i].input))
                segments[size++] = rays_[i];
        if (size == 0) {
            dispatched_ = true;
            return Ok;
        }
        querying_ = true;
        if (!phase.IsCurrent(provider_.provider, provider_.generation, update_)) {
            querying_ = false;
            return ProviderUnavailable;
        }
        phase.Trace(std::span(segments).first(size), std::span(responses).first(size));
        std::size_t index{};
        for (std::size_t i = 0; i < count_; ++i)
            if (!Coincident(rays_[i].input))
                hits_[i] = responses[index++];
        dispatched_ = true;
        querying_ = false;
        return Ok;
    }

    /** @copydoc AudioRaycastOcclusion::Current */
    std::optional<AudioOcclusionValue> AudioRaycastOcclusion::Current(const AudioAcousticSourceHandle source,
                                                                      const AudioAcousticListenerHandle listener) const noexcept {
        if (std::this_thread::get_id() != ownerThread_ || listener != listener_ || !source.IsValid() || source.slot > ramps_.size() ||
            ramps_[source.slot - 1].source != source)
            return std::nullopt;
        auto value = ramps_[source.slot - 1].value;
        value.controlUpdate = update_;
        return value;
    }
}  // namespace Horo::Audio
