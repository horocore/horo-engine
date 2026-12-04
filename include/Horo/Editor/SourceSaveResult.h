#pragma once

/** @file SourceSaveResult.h @brief Publication receipts for a source save or Save All item. */

#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "Horo/Foundation/Result.h"

#include <cstdint>
#include <optional>

namespace Horo::Editor {
    /** @brief Native visibility and durability are distinct outcomes. */
    enum class SourceSaveDisposition : std::uint8_t {
        Durable,
        VisibleDurabilityUnconfirmed
    };

    /** @brief Complete source save receipt; an unconfirmed visible write never claims rollback or a clean base. */
    struct SourceSaveResult final {
        SourceDocumentSnapshot snapshot;
        SourceSaveDisposition disposition{SourceSaveDisposition::Durable};
        std::optional<Error> diagnostic; /**< Preserved filesystem cause for an unconfirmed commit. */
    };

    /** @brief One bounded Save All item; failures remain independently inspectable. */
    struct SourceSaveAllItem final {
        DocumentInstanceId instance;
        Result<SourceSaveResult> result;
    };
}  // namespace Horo::Editor
