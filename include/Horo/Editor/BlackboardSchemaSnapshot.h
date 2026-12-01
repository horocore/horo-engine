#pragma once

/** @file BlackboardSchemaSnapshot.h @brief Detached authored Blackboard source and document revision. */

#include "Horo/AI/BlackboardSchema.h"
#include "Horo/Assets/AssetId.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/Sha256.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Editor {
    /** @brief One authored key. Display text and presentation order are independent of the stable key ID. */
    struct BlackboardSchemaRow final {
        AI::BlackboardKeyDescriptor descriptor;
        std::optional<std::string> displayName; /**< Absent on semantic-only legacy sources. */

        bool operator==(const BlackboardSchemaRow &) const noexcept = default;
    };

    /** @brief Complete detached authoring source for an Asset Registry identity and a stable AI schema identity. */
    struct BlackboardSchemaSource final {
        Assets::AssetId asset;
        AI::BlackboardSchemaId schema;
        std::uint32_t version{1};
        AI::BlackboardUnknownValuePolicy unknownValues{AI::BlackboardUnknownValuePolicy::Reject};
        std::vector<BlackboardSchemaRow> rows; /**< Authored presentation order. */
    };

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

    /** @brief Immutable capture of the exact authored rows and last valid runtime projection for a document revision. */
    struct BlackboardSchemaDocumentSnapshot final {
        DocumentIdentity document;
        std::uint64_t revision{};
        std::shared_ptr<const BlackboardSchemaSource> source;
        std::shared_ptr<const AI::BlackboardSchema> schema;
        std::shared_ptr<const AI::BlackboardSchema> durableSchema;
        std::optional<AI::BlackboardKeyId> nextKey;
        bool dirty{};
        bool conflict{};
        bool canUndo{};
        bool canRedo{};
        std::optional<Sha256Digest> sourceDigest; /**< Last accepted exact file bytes, when the document owns a file. */
        std::size_t sourceBytes{};                /**< Byte count of the same accepted version. */
    };
}  // namespace Horo::Editor
