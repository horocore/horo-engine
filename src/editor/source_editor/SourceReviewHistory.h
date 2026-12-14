#pragma once

/** @file SourceReviewHistory.h @brief Bounded local history for redacted source review applications. */
#include "Horo/Editor/ProposedChangeSet.h"

#include <memory>
#include <optional>

namespace Horo {
    class DurableFileSystem;
}

namespace Horo::Editor {
    class ProjectMutationCoordinator;

    /** @brief Maximum number of recent application records retained per project. */
    inline constexpr std::size_t SourceReviewHistoryCapacity = 16;

    /** @brief Reads the newest valid historical audit without opening or changing any source.
     * @param root Authorized project root. @param stop Cooperative cancellation.
     * @return The latest audit, an empty pointer for absent history, or a typed read/format error.
     */
    [[nodiscard]] Result<std::shared_ptr<const Proposals::SourceReviewAudit>> ReadSourceReviewHistory(const std::filesystem::path &root,
                                                                                                      const CancellationToken &stop = {});

    /** @brief Identity of a published entry, including a visible write that still needs durability confirmation. */
    struct SourceReviewHistoryWrite final {
        std::uint64_t sequence{};             /**< Reused for subsequent writes to this exact application. */
        std::optional<Error> durabilityError; /**< Present when the replacement is visible but its durability is unconfirmed. */
    };

    /** @brief Appends a new application or updates the exact current history entry under the same lease.
     * @param root Authorized project root. @param audit Content-free application receipt.
     * @param sequence Zero for a new entry, otherwise the identity returned by the visible append.
     * @param outcome Exact latest observation of the application.
     * @param mutations Shared project authority. @param files Tracked filesystem. @param stop Cooperative cancellation.
     * @return Published sequence and any durability error, or a typed failure before publication.
     */
    [[nodiscard]] Result<SourceReviewHistoryWrite> WriteSourceReviewHistory(const std::filesystem::path &root,
                                                                            const Proposals::SourceReviewAudit &audit,
                                                                            std::uint64_t sequence,
                                                                            Proposals::SourceReviewDisposition outcome,
                                                                            const ProjectMutationCoordinator &mutations,
                                                                            DurableFileSystem &files, const CancellationToken &stop = {});
}  // namespace Horo::Editor
