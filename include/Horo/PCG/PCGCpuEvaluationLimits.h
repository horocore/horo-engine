#pragma once

/** @file PCGCpuEvaluationLimits.h @brief Resource and scheduling envelope for CPU evaluation. */

#include "Horo/Foundation/Sha256.h"
#include "Horo/PCG/PCGProvenance.h"
#include "Horo/PCG/PCGRegistry.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace Horo {
    class JobSystem;
}

namespace Horo::PCG {
    /** @brief Complete finite resource and scheduling envelope for background or tooling evaluation.
     * @note Evaluation allocates bounded owned storage and synchronously joins structured child work; it is not frame-hot. */
    struct PCGCpuEvaluationLimits final {
        std::size_t
            maximumScratchBytes{}; /**< Complete scratch ceiling including workspace, jobs, provenance and transient node storage. */
        std::size_t maximumCandidateBytes{};    /**< Complete immutable candidate ceiling including retained provenance. */
        std::size_t retainedBytes{};            /**< Complete prior operation charge during replacement. */
        std::uint32_t workers{1};               /**< Stable partitions, 1 through 8; multiworker filter work uses jobs. */
        JobSystem *jobs{};                      /**< Borrowed structured scheduler required when workers exceed one. */
        PCGCapabilitySet grantedCapabilities{}; /**< Exact host grants including an evaluation mode; validation alone cannot evaluate. */
        Sha256Digest numericProfile{};          /**< Required nonzero fingerprint for profile-deterministic nodes. */
        PCGWorldId world{};                     /**< Stable host-owned world identity. */
        std::array<std::int64_t, 3> cell{};     /**< Exact world-cell scope. */
        std::uint64_t numericPolicyVersion{1};  /**< Nonzero seed/order/numeric policy revision. */
        std::size_t maximumPointVisits{32U * 1024U * 1024U};           /**< Complete finite declared node point-visit ceiling. */
        std::size_t maximumSnapshotElementVisits{32U * 1024U * 1024U}; /**< Complete finite spatial lookup visit ceiling. */
        Sha256Digest providerContent{}; /**< Host digest of canonical immutable provider values; revision alone is insufficient. */
    };
}  // namespace Horo::PCG
