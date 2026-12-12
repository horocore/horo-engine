#include "Horo/AI/AIEvaluationEvidence.h"

#include "Horo/AI/AIErrors.h"

#include <algorithm>
#include <utility>

namespace Horo::AI {
    namespace {
        /** @brief Requires exact nonzero digests for every artifact declared by the qualification run. */
        bool ValidProvenance(const AiEvaluationProvenance &provenance) noexcept {
            const Sha256Digest empty;
            return provenance.metricSchemaVersion != 0 && provenance.provider != empty && provenance.platform != empty &&
                   provenance.workload != empty && (!provenance.model || *provenance.model != empty);
        }
    }  // namespace

    AiEvaluationCapture::AiEvaluationCapture(const AiEvaluationGrant &grant, const std::chrono::steady_clock::time_point now)
        : grant_(grant), lastObservation_(now) {}

    AiEvaluationCapture::AiEvaluationCapture(AiEvaluationCapture &&source) noexcept
        : grant_(std::exchange(source.grant_, std::nullopt)),
          lastObservation_(source.lastObservation_),
          metrics_(std::exchange(source.metrics_, {})) {}

    /** @copydoc AiEvaluationCapture::Begin */
    Result<AiEvaluationCapture> AiEvaluationCapture::Begin(const std::optional<AiEvaluationGrant> &grant,
                                                            const std::chrono::steady_clock::time_point now) {
        using Outcome = Result<AiEvaluationCapture>;
        if (!grant || now < grant->grantedAt || now >= grant->expiresAt)
            return Outcome::Failure(MakeError(AIErrors::CapabilityUnavailable));
        if (grant->run == Sha256Digest{} || !ValidProvenance(grant->provenance))
            return Outcome::Failure(MakeError(AIErrors::TaskContextInvalid));
        return Outcome::Success(AiEvaluationCapture(*grant, now));
    }

    /** @brief Checks current consent and invalidates the run on revocation, expiry, or an unreliable clock. */
    Result<void> AiEvaluationCapture::Admit(const std::optional<AiEvaluationGrant> &grant,
                                            const std::chrono::steady_clock::time_point now) {
        if (!grant_ || grant_ != grant || now < lastObservation_ || now >= grant_->expiresAt) {
            Clear();
            return Result<void>::Failure(MakeError(AIErrors::CapabilityUnavailable));
        }
        lastObservation_ = now;
        return Result<void>::Success();
    }

    /** @copydoc AiEvaluationCapture::Record */
    Result<void> AiEvaluationCapture::Record(const std::optional<AiEvaluationGrant> &grant,
                                              const std::chrono::steady_clock::time_point now, const AiEvaluationScenario scenario,
                                              const AiEvaluationMetrics metrics) {
        if (auto admitted = Admit(grant, now); admitted.HasError())
            return admitted;
        const auto index = static_cast<std::size_t>(scenario);
        if (index >= metrics_.size() || metrics.trials == 0 || metrics.passed > metrics.trials)
            return Result<void>::Failure(MakeError(AIErrors::TaskContextInvalid));
        if (metrics_[index].trials != 0)
            return Result<void>::Failure(MakeError(AIErrors::TaskTransitionInvalid));
        metrics_[index] = metrics;
        return Result<void>::Success();
    }

    /** @copydoc AiEvaluationCapture::Export */
    Result<AiEvaluationReport> AiEvaluationCapture::Export(const std::optional<AiEvaluationGrant> &grant,
                                                             const std::chrono::steady_clock::time_point now) {
        using Outcome = Result<AiEvaluationReport>;
        if (auto admitted = Admit(grant, now); admitted.HasError())
            return Outcome::Failure(admitted.ErrorValue());
        if (!grant_->allowExport)
            return Outcome::Failure(MakeError(AIErrors::CapabilityUnavailable));
        if (std::ranges::any_of(metrics_, [](const auto &metrics) { return metrics.trials == 0; }))
            return Outcome::Failure(MakeError(AIErrors::TaskTransitionInvalid));
        return Outcome::Success({AiEvaluationReport::CurrentVersion, grant_->run, grant_->provenance, grant_->expiresAt, metrics_});
    }

    /** @copydoc AiEvaluationCapture::Clear */
    void AiEvaluationCapture::Clear() noexcept {
        grant_.reset();
        metrics_ = {};
    }
}  // namespace Horo::AI
