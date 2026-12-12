#pragma once

/** @file AIEvaluationEvidence.h @brief Opt-in, aggregate-only gameplay AI qualification evidence. */

#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Horo::AI {
    /** @brief Exact identities of the artifacts and execution platform under evaluation. */
    struct AiEvaluationProvenance final {
        std::uint32_t metricSchemaVersion{};
        Sha256Digest provider;
        std::optional<Sha256Digest> model; /**< Empty for a provider without a model artifact. */
        Sha256Digest platform;
        Sha256Digest workload;
        bool operator==(const AiEvaluationProvenance &) const = default;
    };

    /** @brief A host-issued opt-in limited to one qualification run and one retention interval. */
    struct AiEvaluationGrant final {
        Sha256Digest run;
        AiEvaluationProvenance provenance;
        std::chrono::steady_clock::time_point grantedAt;
        std::chrono::steady_clock::time_point expiresAt;
        bool allowExport{};
        bool operator==(const AiEvaluationGrant &) const = default;
    };

    /** @brief Independently reported evaluation scenarios. */
    enum class AiEvaluationScenario : std::uint8_t {
        Failure,
        Bias,
        Replay,
        Offline,
        Count
    };

    /** @brief Aggregate results reported by an offline scenario runner. Contains no entity IDs or provider payload. */
    struct AiEvaluationMetrics final {
        std::uint32_t trials{};
        std::uint32_t passed{};
    };

    /** @brief Bounded report for an explicitly authorized export. The consumer must honor the grant's retention deadline. */
    struct AiEvaluationReport final {
        static constexpr std::uint32_t CurrentVersion = 1;
        std::uint32_t version{CurrentVersion};
        Sha256Digest run;
        AiEvaluationProvenance provenance;
        std::chrono::steady_clock::time_point expiresAt;
        std::array<AiEvaluationMetrics, static_cast<std::size_t>(AiEvaluationScenario::Count)> metrics;
    };

    /** @brief Single-owner offline capture of aggregate qualification results. No production runtime subscribes by default. */
    class AiEvaluationCapture final {
    public:
        AiEvaluationCapture(const AiEvaluationCapture &) = delete;
        AiEvaluationCapture &operator=(const AiEvaluationCapture &) = delete;

        /** @brief Transfers the run and retires the moved-from capture. */
        AiEvaluationCapture(AiEvaluationCapture &&source) noexcept;

        /** @brief Starts a capture after an explicit grant for the exact run.
         * @param grant Current detached authorization, or empty when capture is disabled.
         * @param now Current time from the qualification owner's monotonic clock.
         * @return Empty capture or typed unauthorized/malformed failure.
         */
        [[nodiscard]] static Result<AiEvaluationCapture> Begin(const std::optional<AiEvaluationGrant> &grant,
                                                               std::chrono::steady_clock::time_point now);

        /** @brief Stores one independently reported scenario exactly once.
         * @param grant Current authorization from the owner.
         * @param now Current time from the same clock used at admission.
         * @param scenario Scenario that produced these metrics.
         * @param metrics Counts with a positive trial total and at most that many successes.
         * @return Success or typed authority, clock, malformed, or duplicate failure.
         */
        [[nodiscard]] Result<void> Record(const std::optional<AiEvaluationGrant> &grant, std::chrono::steady_clock::time_point now,
                                          AiEvaluationScenario scenario, AiEvaluationMetrics metrics);

        /** @brief Copies a complete, aggregate-only report under current export consent.
         * @param grant Current authorization for the exact run and provenance.
         * @param now Current time from the same monotonic clock.
         * @return Complete report or typed failure. The capture is cleared on revocation or expiry.
         */
        [[nodiscard]] Result<AiEvaluationReport> Export(const std::optional<AiEvaluationGrant> &grant,
                                                        std::chrono::steady_clock::time_point now);

        /** @brief Erases retained evidence and permanently retires the capture. */
        void Clear() noexcept;

    private:
        AiEvaluationCapture(const AiEvaluationGrant &grant, std::chrono::steady_clock::time_point now);
        Result<void> Admit(const std::optional<AiEvaluationGrant> &grant, std::chrono::steady_clock::time_point now);

        std::optional<AiEvaluationGrant> grant_;
        std::chrono::steady_clock::time_point lastObservation_;
        std::array<AiEvaluationMetrics, static_cast<std::size_t>(AiEvaluationScenario::Count)> metrics_{};
    };
}  // namespace Horo::AI
