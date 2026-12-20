#pragma once

/**
 * @file AssetCookOperationScope.h
 * @brief Target-private cook operation lifecycle and optional history projection.
 */

#include "Horo/Assets/AssetCookService.h"
#include "Horo/Foundation/CancellationToken.h"

#include <optional>
#include <string>

namespace Horo::Assets::Detail {

    /** @brief Match the cook cancellation descriptor, including legacy code-only results from built-in cookers. */
    [[nodiscard]] bool IsCookCancellation(const Error &error) noexcept;

    /** @brief Classify asset output and terminal operation history using the same cook, job and storage evidence. */
    [[nodiscard]] bool IsCancelledCookOutcome(const Error &error) noexcept;

    /**
     * @brief Owns one admitted cook operation's terminal projection until its scope ends.
     * @details The cook control thread exclusively owns this scope. Borrowed stores
     *          outlive it; accepted cook jobs drain before it is destroyed.
     *          An irreversible publication takes precedence over later cancellation or
     *          optional history failures. Destruction contains standard and foreign exceptions.
     */
    class CookOperationScope final {
    public:
        /**
         * @brief Borrows projection authorities for an already admitted cook operation.
         * @param store Optional operation authority that outlives this scope.
         * @param output Optional build-output authority that outlives this scope.
         * @param cancellation Cancellation token retained through preparation and cook.
         * @param observer Optional protocol projection of this operation.
         */
        CookOperationScope(OperationStore *store, BuildOutputStore *output, const CancellationToken &cancellation,
                           AssetCookProgressSink observer);

        /** @brief Attempts the remaining terminal projection without allowing notification exceptions to escape. */
        ~CookOperationScope() noexcept;

        CookOperationScope(const CookOperationScope &) = delete;
        CookOperationScope &operator=(const CookOperationScope &) = delete;

        /** @brief Records the previously admitted identities without allocating. */
        void SetIdentities(BuildOutputSessionId sessionId, std::optional<OperationId> id, std::string_view phase) noexcept;
        /** @brief Tests whether the prepared activity can own the supplied stores' single cook lifecycle. */
        [[nodiscard]] bool CanCook(OperationStore *store, BuildOutputStore *output) const noexcept;
        /** @brief Returns the activity's original cooperative cancellation observer. */
        [[nodiscard]] const CancellationToken &Cancellation() const noexcept;
        /** @brief Finalizes a typed preparation failure without attempting a second terminal projection. */
        void FailPreparation(Error error, BuildOutputRecord record) noexcept;

        /**
         * @brief Records the precommit terminal classification for cleanup.
         * @param cancelled Whether the result represents cancellation rather than failure.
         */
        void RecordOutcome(bool cancelled);

        /**
         * @brief Records irreversible publication before optional success projections run.
         * @pre The durable publication authority has confirmed current-pointer replacement.
         * @post Cleanup can only project success, regardless of later cancellation or errors.
         */
        void RecordCommitted() noexcept;

        /**
         * @brief Classifies a typed cook cancellation error for precommit cleanup.
         * @param error Error whose domain and code determine cancellation classification.
         */
        void RecordError(const Error &error);

        /**
         * @brief Updates the optional operation authority with a running stage.
         * @param phase Stable stage identifier.
         * @param message User-facing progress message.
         * @param progress Completion fraction for the operation.
         * @throws Propagates allocation or store exceptions before terminal success.
         */
        void Update(std::string phase, std::string message, float progress);

        /**
         * @brief Independently attempts successful output and operation projections, containing all exceptions.
         * @param message Success description shared by both optional projections.
         * @post The scope is complete after both projections have been attempted.
         */
        void Succeed(std::string message) noexcept;

        /**
         * @brief Appends a record correlated with this cook's identities when output is present.
         * @param record Owned diagnostic to append.
         * @throws Propagates allocation or output-store exceptions to the owning control scope.
         */
        void Publish(BuildOutputRecord record) const;

    private:
        /** @brief Attempts authoritative success even when output delivery failed and contains optional history failures.
         * @param message Success description for the operation projection.
         */
        void CompleteProjection(std::string message) noexcept;

        /** @brief Selects committed success or the recorded precommit outcome when no terminal projection was attempted. */
        void FinalizeProjection();

        /** @brief Projects precommit cancellation or failure without rewriting committed success. */
        void PublishUncommittedOutcome();

        /** @brief Forward the retained operation and bounded phase without allocating or affecting publication. */
        void NotifyProgress(std::string_view phase) const noexcept;

        OperationStore *store_{};
        BuildOutputStore *output_{};
        CancellationToken cancellation_;
        AssetCookProgressSink observer_;
        BuildOutputSessionId sessionId_;
        std::optional<OperationId> id_;
        float progress_{};
        bool completed_{false};
        bool committed_{false};
        std::optional<bool> cancelledResult_;
    };

}  // namespace Horo::Assets::Detail
