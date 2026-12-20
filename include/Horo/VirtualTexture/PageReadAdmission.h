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

    /** @brief Host classification at one owner safe point. Only explicitly disposable pages may be proposed. */
    enum class PageRetention : std::uint8_t {
        Protected,
        Required,
        Pinned,
        Uploading,
        Replacing,
        Retiring,
        Disposable
    };

    /** @brief Owner-supplied evidence for a live CPU delivery. The host retains the buffer and all lease authority. */
    struct DecodedPageCandidate final {
        DecodedPageSnapshot page;
        PageRetention retention{PageRetention::Protected}; /**< Derived from current host leases, never consumer count. */
        std::uint8_t priority{};                           /**< Lower priority is evicted first. */
        std::uint64_t lastDemandTick{};                    /**< Most recent qualified demand on the allowance clock. */
    };

    /** @brief Feature-local pressure requested by the reservation owner, independent of dispatch capacity. */
    struct PageEvictionPressure final {
        std::size_t requestedBytes{};
        std::uint64_t minimumIdleTicks{}; /**< A page is eligible exactly at the minimum age. */
    };

    /** @brief Advisory selection only. No bytes have been released or credited. */
    struct PageEvictionSelection final {
        std::optional<std::size_t> index; /**< Index in the unchanged candidate span, empty if none should retire. */
        std::size_t candidateBytes{};     /**< Actual decoded bytes of this candidate, zero if none. */
        std::size_t remainingBytes{};     /**< Additional pressure after hypothetical retirement of this page. */
    };

    /**
     * @brief Selects one disposable decoded page by ascending priority, last demand tick, mip, row and column.
     * @param provider Active provider opening. Reopening identical content invalidates old delivery evidence.
     * @param allowance Host generation fences, candidate bound and clock. Read dispatch budgets are unused.
     * @param pressure Requested reduction and idle hysteresis. Zero pressure never selects a page.
     * @param candidates Current deliveries in strictly increasing (mip, y, x) order, one charge per page.
     * @return One proposal or shortfall after full validation, or a typed rejection without mutation.
     * @pre Serialize selection with replacement and lease changes. Use the index only at this safe point.
     * @post The owner must recheck the selected scope and pins before retirement and wait for all release acknowledgements.
     */
    [[nodiscard]] Result<PageEvictionSelection> SelectDecodedPageVictim(const PageProvider &provider, const PageReadAllowance &allowance,
                                                                        PageEvictionPressure pressure,
                                                                        std::span<const DecodedPageCandidate> candidates);
}  // namespace Horo::VirtualTexture
