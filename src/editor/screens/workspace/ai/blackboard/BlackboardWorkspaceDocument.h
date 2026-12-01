#pragma once

/** @file BlackboardWorkspaceDocument.h @brief Blackboard revision and presentation evidence published by the workspace. */

#include "Horo/Editor/BlackboardSchemaSnapshot.h"
#include "Horo/Foundation/Result.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace Horo::Application {
    struct BlackboardUsageReview;
}  // namespace Horo::Application

namespace Horo::Editor {
    struct DocumentRecoveryRecord;

    /** @brief Current Blackboard document, including pending reference review and navigation evidence. */
    struct BlackboardWorkspaceDocument final {
        BlackboardSchemaDocumentSnapshot snapshot;
        std::optional<Error> diagnostic;
        bool usageReviewAvailable{};
        bool reviewingUsages{};
        std::shared_ptr<const Application::BlackboardUsageReview> usageReview;
        std::optional<BlackboardReferenceEditPreview> referencePreview;
        bool referenceEditReady{};
        bool referenceEditStaged{};
        AI::BlackboardKeyId diagnosticKey;
        std::uint64_t diagnosticKeyRequest{};
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
    };
}  // namespace Horo::Editor
