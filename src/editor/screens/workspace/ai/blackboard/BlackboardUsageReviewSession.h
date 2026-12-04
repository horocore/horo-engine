#pragma once

/** @file BlackboardUsageReviewSession.h @brief Owner-lane lifetime of one asynchronous Blackboard usage review. */

#include "Horo/Editor/BlackboardReferenceEdit.h"
#include "Horo/Foundation/JobHandle.h"

#include <functional>
#include <memory>
#include <optional>

namespace Horo {
    class CancellationToken;
    class JobSystem;
}  // namespace Horo

namespace Horo::AI {
    class DecisionNodeGeneration;
}

namespace Horo::Application {
    struct BlackboardUsageReview;
}

namespace Horo::Editor {
    /** @brief Exact workspace publication context retained while a review is scheduled. */
    struct BlackboardUsageReviewContext final {
        BlackboardDocumentFence fence;
        std::optional<BlackboardReferenceEditPreview> preview;
        std::shared_ptr<const AI::DecisionNodeGeneration> generation;
    };

    /** @brief Detached terminal result delivered once to the owner for its publication checks. */
    struct BlackboardUsageReviewCompletion final {
        BlackboardUsageReviewContext context;
        JobTerminalResult terminal;
        std::shared_ptr<const Application::BlackboardUsageReview> review; /**< Result supplied by a successful capture. */
    };

    /**
     * @brief Admits one Blackboard usage review to the host's I/O lane and joins it on retirement.
     * @details All methods are owner-lane operations. Only the scheduled capture writes the result slot.
     * The owner reads it after the job's terminal publication and retains authority to reject stale results.
     * The scheduler and any service borrowed by the capture must outlive the session's last join.
     */
    class BlackboardUsageReviewSession final {
    public:
        /** @brief Starts empty on the workspace owner lane. */
        BlackboardUsageReviewSession() = default;
        /** @brief Requests cancellation and joins any capture before releasing its retained context. */
        ~BlackboardUsageReviewSession();

        BlackboardUsageReviewSession(const BlackboardUsageReviewSession &) = delete;
        BlackboardUsageReviewSession &operator=(const BlackboardUsageReviewSession &) = delete;

        using Review = std::shared_ptr<const Application::BlackboardUsageReview>;
        /** @brief Read-only I/O callback returning the detached review or its typed failure. */
        using Capture = std::function<Result<Review>(const CancellationToken &)>;

        /** @brief Indicates whether a capture still occupies the session, including unconsumed completion. */
        [[nodiscard]] bool Active() const noexcept;

        /** @brief Submits one immutable capture and retains its exact workspace context.
         * @param jobs Host-owned job system with an available I/O lane.
         * @param context Retained fence and proposal evidence.
         * @param capture Operation with owned input and explicitly borrowed project services.
         * @return True when admitted, false when occupied, or the original submission failure.
         */
        [[nodiscard]] Result<bool> Start(JobSystem &jobs, BlackboardUsageReviewContext context, Capture capture);

        /** @brief Takes a terminal completion once. @return Empty while idle or the capture is running. */
        [[nodiscard]] std::optional<BlackboardUsageReviewCompletion> TakeCompletion();

        /** @brief Cancels pending work for one exact document opening without waiting. @param instance Retired or edited opening. */
        void CancelFor(DocumentInstanceId instance);

        /** @brief Cancels and joins pending work, discarding any unconsumed publication. */
        void Stop();

    private:
        struct Work final {
            JobHandle job;
            BlackboardUsageReviewContext context;
            std::shared_ptr<Review> result;
        };

        std::optional<Work> work_;
    };
}  // namespace Horo::Editor
