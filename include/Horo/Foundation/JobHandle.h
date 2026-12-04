#pragma once

/**
 * @file JobHandle.h
 * @brief Durable job identity, observation, cancellation, and join contracts.
 */

#include "Horo/Foundation/ConfigurationRevision.h"
#include "Horo/Foundation/OperationId.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Time.h"

#include <array>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace Horo {
    /** @brief Stable process-local identity assigned to an accepted job. */
    using JobId = std::uint64_t;

    /** @brief Process-local identity correlating structured child work without creating a user-facing operation. */
    struct TaskGroupId final {
        std::uint64_t value{};

        [[nodiscard]] constexpr explicit operator bool() const noexcept {
            return value != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const TaskGroupId &) const noexcept = default;
    };

    /** @brief Lifecycle state of an accepted job. */
    enum class JobState : std::uint8_t {
        Queued,
        Running,
        Succeeded,
        Failed,
        Cancelled,
    };

    /** @brief Inline bounded progress phase name that never allocates while a job reports progress. */
    class JobProgressPhase final {
    public:
        static constexpr std::size_t MaximumBytes = 128;

        /** @brief Constructs the empty initial phase. */
        JobProgressPhase() = default;

        /** @brief Returns the exact admitted UTF-8 bytes. @return Borrowed view owned by this value. */
        [[nodiscard]] std::string_view View() const noexcept {
            return {characters_.data(), size_};
        }

        /** @brief Checks whether no phase has been published. @return True only for the empty initial phase. */
        [[nodiscard]] bool Empty() const noexcept {
            return size_ == 0;
        }

        [[nodiscard]] friend bool operator==(const JobProgressPhase &left, const std::string_view right) noexcept {
            return left.View() == right;
        }

        [[nodiscard]] constexpr auto operator<=>(const JobProgressPhase &) const noexcept = default;

    private:
        friend class JobExecutionContext;
        explicit JobProgressPhase(std::string_view value) noexcept;

        std::array<char, MaximumBytes> characters_{};
        std::uint8_t size_{};
    };

    /** @brief Monotonic progress within one bounded named phase. */
    struct JobProgress final {
        JobProgressPhase phase;
        std::optional<float> value;
    };

    /** @brief Queue, execution and terminal timestamps from the scheduler monotonic clock. */
    struct JobTiming final {
        std::chrono::steady_clock::time_point submittedAt{};
        std::optional<std::chrono::steady_clock::time_point> startedAt;
        std::optional<std::chrono::steady_clock::time_point> finishedAt;
    };

    /** @brief Immutable typed result installed by the job's first terminal transition; only success has no error. */
    struct JobTerminalResult final {
        JobState state{JobState::Failed};
        std::optional<Error> error;
    };

    /**
     * @brief Explicitly acknowledges cooperative cancellation from a job callback.
     * @param cause Optional typed reason retained beneath the job cancellation identity.
     * @return The cancellation result to return from a job callback.
     */
    [[nodiscard]] Result<void> JobCancelled(std::optional<Error> cause = std::nullopt);

    /** @brief Checks the exact Foundation cancellation identity, including its owning domain. @return True only for job.cancelled. */
    [[nodiscard]] bool IsJobCancelled(const Error &error) noexcept;

    /** @brief Snapshot of an accepted job's immutable identity and current durable state. */
    struct JobSnapshot {
        JobId id = 0;
        JobState state = JobState::Queued;
        JobProgress progress;
        JobTiming timing;
        std::optional<JobTerminalResult> terminalResult;
        std::optional<OperationId> operationId;
        TaskGroupId taskGroupId;
        std::optional<ConfigurationRevision> configurationRevision;
        std::optional<Error> error;
    };

    /** @brief Selects the caller-affinity rule for one bounded wait. */
    enum class WaitPolicy : std::uint8_t {
        WorkerOnly,
        MainThreadPumpAllowed,
        ForbiddenOnOwnerThread,
        OwnerThreadBlockAllowed,
    };

    /** @brief Explicit finite policy for a bounded job wait. */
    struct JoinOptions {
        WaitPolicy waitPolicy{WaitPolicy::WorkerOnly}; /**< Caller-affinity rule checked before observing completion. */
        Duration timeout{};                            /**< Maximum duration of this wait. */
    };

    struct JobRecord;

    /** @brief Move-only reference to a durable accepted job record. */
    class JobHandle {
    public:
        JobHandle() = default;
        JobHandle(const JobHandle &) = delete;
        JobHandle &operator=(const JobHandle &) = delete;
        JobHandle(JobHandle &&) noexcept = default;
        JobHandle &operator=(JobHandle &&) noexcept = default;

        /** @brief Waits until the job reaches its single terminal state.
         * @return Success, the retained failure, job.cancelled, or job.wait_capacity_deadlock for a callback dependency cycle/cross-lane
         * wait.
         */
        [[nodiscard]] Result<void> Wait() const;
        /**
         * @brief Waits under a finite affinity policy, optionally helping only this exact queued record.
         * @param options Caller-affinity rule and maximum wait duration. `MainThreadPumpAllowed` and `WorkerOnly` may claim
         * this record for inline execution; `OwnerThreadBlockAllowed` waits without pumping. Unrelated queued jobs are never pumped.
         * @return Terminal job result, or a typed forbidden, deadlock-risk or timeout error. Policy validation occurs even
         * if the job is already terminal. Callbacks cannot synchronously join another resource lane. A timeout does not change
         * the job lifecycle, so the handle remains safely retryable. CPU helpers share the configured execution capacity;
         * I/O helpers require an already executing same-lane callback and reuse its permit.
         */
        [[nodiscard]] Result<void> Wait(const JoinOptions &options) const;
        /** @brief Returns the stable identifier assigned at successful submission. */
        [[nodiscard]] JobId Id() const noexcept;
        /** @brief Returns an owned consistent snapshot even after bounded store eviction. */
        [[nodiscard]] std::optional<JobSnapshot> Snapshot() const;
        /** @brief Requests cooperative cancellation through this durable record lease; terminal work is unchanged. */
        [[nodiscard]] Result<void> RequestCancel() const;

    private:
        friend class JobSystem;
        friend class TaskGroup;

        explicit JobHandle(std::shared_ptr<JobRecord> record) : m_record(std::move(record)) {}

        std::shared_ptr<JobRecord> m_record;
    };
}  // namespace Horo
