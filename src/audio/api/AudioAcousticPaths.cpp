#include "Horo/Audio/AudioAcousticPaths.h"

#include <algorithm>
#include <cmath>

namespace Horo::Audio {
    namespace {
        /** @brief Reject nonfinite or out-of-range attenuation and delays before numeric processing. */
        [[nodiscard]] bool Bounded(const float value, const float limit) noexcept {
            return std::isfinite(value) && value >= 0.0F && value <= limit;
        }

        /** @brief Widen before squaring to avoid overflow and rounding valid directions outside the tolerance. */
        [[nodiscard]] bool ValidDirection(const Math::Vec3 direction) noexcept {
            if (!Math::IsFinite(direction))
                return false;
            const double x = direction.x;
            const double y = direction.y;
            const double z = direction.z;
            return std::abs(x * x + y * y + z * z - 1.0) <= 0.0001;
        }

        /** @brief Never forward partial paths, stale arrivals or inactive provider padding. */
        [[nodiscard]] AudioAcousticPathOutcome Project(const AudioAcousticPathResult &result, const AudioAcousticStatus scalar,
                                                       const AudioAcousticPathQuality &quality) noexcept {
            using enum AudioAcousticStatus;
            if (scalar != Ok)
                return {scalar, {}};
            if (result.state != AudioAcousticPathState::Ready && result.arrivals.count != 0)
                return {InvalidResult, {}};
            if (result.state == AudioAcousticPathState::Unavailable)
                return {ProviderUnavailable, {}};
            if (result.state == AudioAcousticPathState::Failed)
                return {ProviderFailed, {}};
            if (result.state != AudioAcousticPathState::Ready)
                return {InvalidResult, {}};
            if (const auto status = quality.Classify(result.arrivals); status != Ok)
                return {status, {}};

            AudioAcousticPathOutcome outcome{Ok, {}};
            std::copy_n(result.arrivals.paths.begin(), result.arrivals.count, outcome.arrivals.paths.begin());
            outcome.arrivals.count = result.arrivals.count;
            return outcome;
        }
    }  // namespace

    /** @copydoc ValidateAudioAcousticPathSet */
    bool ValidateAudioAcousticPathSet(const AudioAcousticPathSet &paths) noexcept {
        if (paths.count == 0 || paths.count > paths.paths.size())
            return false;
        for (std::size_t index = 0; index < paths.count; ++index) {
            const auto &path = paths.paths[index];
            if (!Bounded(path.delaySeconds, MaximumAudioAcousticPathDelaySeconds) || !ValidDirection(path.direction))
                return false;
            for (const float gain : path.gains)
                if (!Bounded(gain, 1.0F))
                    return false;
        }
        return true;
    }

    /** @copydoc AudioAcousticPathQuality::IsValid */
    bool AudioAcousticPathQuality::IsValid() const noexcept {
        return maximumPaths <= MaximumAudioAcousticPaths && Bounded(maximumDelaySeconds, MaximumAudioAcousticPathDelaySeconds);
    }

    /** @copydoc AudioAcousticPathQuality::Classify */
    AudioAcousticStatus AudioAcousticPathQuality::Classify(const AudioAcousticPathSet &arrivals) const noexcept {
        using enum AudioAcousticStatus;
        if (!IsValid())
            return InvalidCapabilities;
        if (!ValidateAudioAcousticPathSet(arrivals))
            return InvalidResult;
        if (arrivals.count > maximumPaths)
            return BudgetExceeded;
        for (const auto &path : std::span{arrivals.paths}.first(arrivals.count))
            if (path.delaySeconds > maximumDelaySeconds)
                return BudgetExceeded;
        return Ok;
    }

    /** @copydoc AdvanceAudioAcousticPaths */
    AudioAcousticStatus AdvanceAudioAcousticPaths(AudioAcousticQueryLedger &ledger, const AudioAcousticPathUpdate &update,
                                                  AudioAcousticPathReport &report) noexcept {
        using enum AudioAcousticStatus;
        if (!update.quality.IsValid())
            return InvalidCapabilities;
        if (update.results.size() > MaximumAudioAcousticSources || update.candidates.size() > MaximumAudioAcousticSources)
            return InvalidQuery;
        for (const auto &candidate : update.candidates)
            if (candidate.input.feature != AudioAcousticFeature::Occlusion)
                return InvalidQuery;
        std::array<AudioAcousticResult, MaximumAudioAcousticSources> direct{};
        for (std::size_t index = 0; index < update.results.size(); ++index) {
            direct[index] = update.results[index].occlusion;
            if (direct[index].feature != AudioAcousticFeature::Occlusion)
                return InvalidResult;
        }
        const AudioAcousticUpdate batch{update.controlUpdate,
                                        update.elapsedMilliseconds,
                                        update.listener,
                                        update.budget,
                                        std::span{direct}.first(update.results.size()),
                                        update.candidates};
        if (const auto status = ledger.Advance(batch, report.control); status != Ok)
            return status;
        report.results = {};
        report.resultCount = update.results.size();
        report.controlUpdate = update.controlUpdate;
        report.elapsedMilliseconds = update.elapsedMilliseconds;
        report.listener = update.listener;
        report.quality = update.quality;
        for (std::size_t index = 0; index < update.results.size(); ++index) {
            auto &outcome = report.results[index];
            outcome = Project(update.results[index], report.control.results[index].status, update.quality);
            outcome.provider = direct[index].provider;
            outcome.providerGeneration = direct[index].providerGeneration;
        }
        return Ok;
    }
}  // namespace Horo::Audio
