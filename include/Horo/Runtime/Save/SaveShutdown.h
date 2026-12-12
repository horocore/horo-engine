#pragma once

/** @file SaveShutdown.h
 * @brief Owner-thread suspend, background and orderly quit save coordination.
 */

#include "Horo/Foundation/Time.h"
#include "Horo/Runtime/Save/SaveOperationArbiter.h"

#include <chrono>
#include <thread>

namespace Horo::Runtime {
    /** @brief Host transition requested before suspending simulation or tearing down the session. */
    enum class SaveShutdownKind : std::uint8_t {
        Suspend,
        Background,
        Quit
    };

    /** @brief Product choice when a transition save is known to have failed before publication. */
    enum class SaveShutdownRequirement : std::uint8_t {
        BestEffort,
        Required
    };

    /** @brief Trusted host admission for the cooked, pre-authorized single suspend slot. */
    struct SaveShutdownRequest final {
        SaveShutdownKind kind{SaveShutdownKind::Suspend};
        SaveShutdownRequirement requirement{SaveShutdownRequirement::Required};
        SaveOperationDescriptor operation;
        SaveArbiterAddress address;
        std::chrono::steady_clock::time_point deadline; /**< Platform limit. An earlier operation deadline wins. */
        Duration captureBudget;                        /**< Product limit on synchronous capture. */
    };

    /** @brief Exact outstanding ownership at the retirement boundary, including pending capture and cleanup work. */
    struct SaveShutdownResources final {
        OperationId operation{};
        std::size_t workers{};              /**< Includes callbacks and any producer still able to touch operation state. */
        std::size_t temporaryGenerations{}; /**< Staging artifacts awaiting retirement or transfer to recovery. */
        std::uint64_t retainedBytes{};      /**< Snapshot, I/O or dependency leases still owned by the transition. */
    };

    /** @brief Only Committed and BestEffortMissed permit graceful transition. */
    enum class SaveShutdownDisposition : std::uint8_t {
        Pending,
        ShutdownIncomplete, /**< Deadline reached with outstanding publication or cleanup. Keep dependencies alive. */
        Committed,
        BestEffortMissed,
        RequiredSaveFailed,
        ReconciliationRequired
    };

    /** @brief Nonblocking decision separate from the operation's actual publication evidence. */
    struct SaveShutdownSnapshot final {
        SaveShutdownDisposition disposition{SaveShutdownDisposition::Pending};
        SaveOperationSnapshot operation;
        SaveShutdownResources resources;
        Duration captureBudget; /**< Upper bound at this poll. Zero forbids starting a new capture. */
        bool deadlineExpired{};
    };

    /**
     * @brief Single host transition borrowing the session arbiter until operation and resource retirement.
     *
     * Stop competing admission first. The host checks authority, cooldown, confirmation and exact slot
     * generation, revalidates under the storage lease, and drives the existing capture and commit paths.
     * Workers never reference this adapter. On timeout retain all owners and continue polling. Forced
     * termination offers no callback guarantee. The host acknowledges terminal arbiter records separately.
     */
    class SaveShutdown final {
    public:
        /** @brief Binds a one-shot transition to the calling thread. @param arbiter Session owner, borrowed through retirement. */
        explicit SaveShutdown(SaveOperationArbiter &arbiter) noexcept;
        SaveShutdown(const SaveShutdown &) = delete;
        SaveShutdown &operator=(const SaveShutdown &) = delete;

        /** @brief Selects a suspend save on an idle arbiter before the host stops servicing safe points.
         * @param policy Cooked project capability. @param request Authorized host request.
         * @param now Current monotonic time. @return Selected operation awaiting capture or an admission error.
         */
        [[nodiscard]] Result<SaveOperationHandle> Begin(const CookedSaveProjectPolicy &policy, SaveShutdownRequest request,
                                                         std::chrono::steady_clock::time_point now);

        /** @brief Requests precommit cancellation on expiry and settles only after exact host retirement.
         * @param resources Live retirement evidence for this operation. @param now Nondecreasing monotonic time.
         * @return Current transition decision or a typed ownership, clock or lifecycle error.
         * @post A permitted Quit closes the arbiter. Background and suspend preserve session admission.
         */
        [[nodiscard]] Result<SaveShutdownSnapshot> Poll(SaveShutdownResources resources, std::chrono::steady_clock::time_point now);

    private:
        SaveOperationArbiter &arbiter_;
        const std::thread::id owner_;
        SaveOperationHandle operation_;
        SaveShutdownKind kind_{};
        SaveShutdownRequirement requirement_{};
        Duration captureBudget_;
        std::chrono::steady_clock::time_point lastPoll_;
        std::optional<SaveShutdownSnapshot> settled_;
        bool polling_{};
    };
}  // namespace Horo::Runtime
