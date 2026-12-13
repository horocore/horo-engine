#pragma once

/** @file SaveRepositoryJournal.h
 * @brief Private, worker-only persistence seam shared by the optional reference adapters. */

#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Save/SaveRepository.h"

namespace Horo::Runtime::RepositoryDetail {
    enum class WriteOutcome {
        Committed,
        Capacity,
        Cancelled,
        Failed,
        Unknown
    };

    class Journal {
    public:
        virtual ~Journal() = default;
        /** @brief Acquire the dedicated lease and return the last committed version. */
        virtual bool Open(SaveRepositoryHead &head, SaveRepositoryLimits limits) = 0;
        /** @brief Read one bounded batch at its prior revision, filling in the original writer epoch. */
        virtual bool Read(SaveRepositoryHead &prior, SaveRepositoryTransaction &batch, Sha256Digest &digest) = 0;
        virtual WriteOutcome Append(const SaveRepositoryHead &prior, const SaveRepositoryTransaction &batch, const Sha256Digest &digest,
                                    const CancellationToken &stop) noexcept = 0;
        virtual bool Fence(const SaveRepositoryHead &prior) noexcept = 0;
    };

    [[nodiscard]] Result<std::unique_ptr<ISaveRepository>> Open(SaveRepositoryScope scope, SaveRepositoryLimits limits,
                                                                std::unique_ptr<Journal> journal);
}  // namespace Horo::Runtime::RepositoryDetail
