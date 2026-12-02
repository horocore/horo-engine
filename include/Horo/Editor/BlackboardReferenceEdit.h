#pragma once

/** @file BlackboardReferenceEdit.h @brief Frozen document fence and validated durable-key edit candidate. */

#include "Horo/AI/AIIdentity.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"

#include <cstdint>
#include <memory>

namespace Horo::AI {
    class BlackboardSchema;
}

namespace Horo::Editor {
    struct BlackboardSchemaSource;

    /** @brief Exact workspace revision captured when a command or dirty-close decision was offered. */
    struct BlackboardDocumentFence final {
        DocumentInstanceId instance;
        std::uint64_t revision{};
    };

    /** @brief Validated, detached candidate for explicit durable-key reference resolution. */
    struct BlackboardReferenceEditPreview final {
        BlackboardDocumentFence fence;
        AI::BlackboardKeyId key;
        std::shared_ptr<const BlackboardSchemaSource> source;
        std::shared_ptr<const AI::BlackboardSchema> schema;
    };
}  // namespace Horo::Editor
