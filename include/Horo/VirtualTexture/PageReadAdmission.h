#pragma once

/** @file PageReadAdmission.h @brief Selects one eligible CPU page read inside a host-granted reservation. */

#include "Horo/VirtualTexture/PageReadGroup.h"

#include <span>

namespace Horo::VirtualTexture {
    /** @brief One already coalesced pending page and its current leading consumer. */
    struct PendingPageRead final {
        PageReadScope scope;
        PageConsumer consumer;
        bool required{};
        std::uint8_t priority{};  /**< Larger values run first within the same criticality class. */
        std::uint64_t queuedAt{}; /**< Owner tick at initial admission, retained through deferral. */
    };

    /** @brief The host reserves one read, decode and completion slot before passing this CPU allowance. */
    struct PageReadAllowance final {
        std::uint64_t descriptorGeneration{};
        std::uint64_t deviceGeneration{};
        std::uint64_t reservation{};
        std::uint64_t reservationGeneration{};
        std::size_t maximumCandidates{};
        std::size_t maximumConsumers{};
        std::size_t decodedBytes{}; /**< Remaining decoded capacity for the single dispatch. */
        std::uint64_t tick{};
        std::uint64_t ticksPerPriorityStep{}; /**< Positive policy interval. Priority saturates at 255. */
    };

    /** @brief The only queue entry the host can remove and transfer into its active group inventory. */
    struct PageReadDispatch final {
        std::size_t index{};
        std::unique_ptr<PageReadGroup> group;
    };

    /**
     * @brief Admits one read without mutating the caller's bounded queue. No I/O or worker join on the owner lane.
     * @param provider Active opening for all candidates.
     * @param jobs Host job system with independent background admission.
     * @param allowance One host-granted CPU dispatch window. The host retains all accounting until retirement.
     * @param pending Strictly increasing (mip, y, x) queue with one entry per page, stable throughout this call.
     * @return Selected index and group, empty when all demand is cancelled or absent, or typed failure with no dispatch.
     */
    [[nodiscard]] Result<std::optional<PageReadDispatch>> DispatchPageRead(const PageProvider &provider, const JobSystem &jobs,
                                                                           const PageReadAllowance &allowance,
                                                                           std::span<const PendingPageRead> pending);
}  // namespace Horo::VirtualTexture
