#pragma once

/**
 * @file SaveOperationSnapshot.h
 * @brief Detached progress and outcome values published by a save operation.
 */

#include "Horo/Foundation/OperationStore.h"
#include "Horo/Foundation/Result.h"

#include <chrono>
#include <cstdint>
#include <optional>

namespace Horo::Runtime {
    /** @brief Save-domain operation admitted under an application-owned OperationId. */
    enum class SaveOperationKind : std::uint8_t {
        Save,
        Load,
        RefreshCatalog,
        Delete
    };

    /** @brief Observable nonterminal and terminal operation lifecycle. */
    enum class SaveOperationState : std::uint8_t {
        Queued,
        Running,
        Completed,
        Failed,
        Cancelled
    };

    /** @brief Typed save/load pipeline stage; operations may skip stages not applicable to their kind. */
    enum class SaveOperationStage : std::uint8_t {
        Queued,
        CapturingSnapshot,
        Serializing,
        FinalizingArchive,
        WritingTemporary,
        CommitStarted,
        VerifyingArchive,
        Migrating,
        PreparingRestore,
        ReadyToCommit,
        ApplyingState,
        RefreshingCatalog,
        Deleting
    };

    /** @brief Durable publication evidence carried by terminal operation snapshots. */
    enum class SaveOperationCommitOutcome : std::uint8_t {
        NotCommitted,
        Committed,
        Unknown
    };

    /** @brief Source of the cooperative cancellation request that won before commit. */
    enum class SaveCancellationReason : std::uint8_t {
        None,
        Caller,
        Parent,
        Deadline,
        Shutdown
    };

    /** @brief Bounded exact work-unit progress for one typed stage. */
    struct SaveOperationProgress final {
        std::uint64_t completedUnits{}; /**< Completed work units, no greater than totalUnits. */
        std::uint64_t totalUnits{1};    /**< Positive stage-local work-unit bound. */

        /** @brief Returns normalized progress without changing the exact counters. @return Value in [0, 1]. */
        [[nodiscard]] double Fraction() const noexcept;
    };

    /** @brief Owned immutable projection safe to copy from any allowed thread. */
    struct SaveOperationSnapshot final {
        OperationId operation{};                                                     /**< Application OperationStore identity. */
        SaveOperationKind kind{SaveOperationKind::Save};                             /**< Admitted operation kind. */
        SaveOperationState state{SaveOperationState::Queued};                        /**< Current or terminal lifecycle state. */
        SaveOperationStage stage{SaveOperationStage::Queued};                        /**< Current typed pipeline stage. */
        SaveOperationProgress progress{};                                            /**< Exact stage-local progress. */
        SaveOperationCommitOutcome commit{SaveOperationCommitOutcome::NotCommitted}; /**< Publication evidence. */
        SaveCancellationReason cancellationReason{SaveCancellationReason::None};     /**< Winning/requested cause. */
        bool cancellationRequested{};                                                /**< Cooperative request is pending or won. */
        bool cancellable{true};                                                      /**< False after the atomic commit gate. */
        std::optional<std::chrono::steady_clock::time_point> deadline;               /**< Process-local admitted deadline. */
        std::optional<Error> terminalError;                                          /**< Preserved terminal cause, when any. */
        std::uint64_t revision{1};                                                   /**< Monotonic snapshot revision. */

        /** @brief Reports whether this snapshot is immutable terminal state. @return True for completed, failed, or cancelled. */
        [[nodiscard]] bool IsTerminal() const noexcept;
    };
}  // namespace Horo::Runtime
