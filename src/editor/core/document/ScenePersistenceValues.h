#pragma once

/** @file ScenePersistenceValues.h @brief Durable file identity and exact Scene recovery evidence. */

#include "editor/core/document/EditorDocumentRevision.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace Horo::Editor {
    /** @brief Exact canonical scene-file identity captured from its durable bytes. */
    struct SceneFileFingerprint {
        bool exists{};
        std::uintmax_t byteSize{};
        std::string checksum;

        [[nodiscard]] bool operator==(const SceneFileFingerprint &) const noexcept = default;
    };

    /** @brief Redacted evidence that one reviewed edit produced a recovery snapshot. */
    struct SceneApprovalRecoveryReceipt {
        static constexpr std::size_t MaximumAffectedObjects = 16; /**< Bounded authored Scene proposal scope. */
        std::uint64_t reviewId{};
        DocumentRevision baseRevision;
        DocumentStateId committedState;
        std::size_t affectedObjects{};
        bool spatialImpactConfirmed{};
        [[nodiscard]] bool operator==(const SceneApprovalRecoveryReceipt &) const noexcept = default;

        /** @brief Tests whether the snapshot is the exact revision published by this approval.
         * @param revision Snapshot revision. @param state Snapshot state.
         * @return Whether both identities match the approved commit.
         */
        [[nodiscard]] bool Matches(DocumentRevision revision, DocumentStateId state) const noexcept {
            return revision.value != 0 && baseRevision.value == revision.value - 1 && committedState == state;
        }
    };
}  // namespace Horo::Editor
