#pragma once

/** @file RestoreAggregatePublication.h @brief Synchronous no-fail transfer at a staged restore's commit gate. */

#include "Horo/Foundation/Result.h"

namespace Horo::Runtime {
    /** @brief Last owner-local fallible check, immediately before the existing commit gate.
     * @details Runs after all preparation/provider validation. Implementations validate every
     * fallible prerequisite before arming their private owners, invoke no callbacks after arm,
     * and retain those exact owners through publication or rollback. This is not a commit gate.
     */
    class IStagedRestoreFinalPublicationCheck {
    public:
        virtual ~IStagedRestoreFinalPublicationCheck() = default;
        /** @brief Validates and arms exact private owners; failure leaves live roots unchanged. */
        [[nodiscard]] virtual Result<void> ValidateAndArm() = 0;
    };

    /**
     * @brief Host-owned transfer of the remaining aggregate roots at the restore commit gate.
     * @details The owner validates and reserves every root before calling Activate. Publication must
     *          only transfer prepared ownership, without allocation, observers, provider work or failure.
     *          The object and every borrowed authority must outlive the synchronous Activate call.
     */
    class IStagedRestoreAggregatePublication : public IStagedRestoreFinalPublicationCheck {
    public:
        virtual ~IStagedRestoreAggregatePublication() = default;

        /** @brief Legacy aggregates have no separate final owner claim. */
        [[nodiscard]] Result<void> ValidateAndArm() override {
            return Result<void>::Success();
        }

        /** @brief Transfers the prepared aggregate roots before operation completion becomes observable. */
        virtual void PublishPrepared() noexcept = 0;

    protected:
        IStagedRestoreAggregatePublication() = default;
    };
}  // namespace Horo::Runtime
