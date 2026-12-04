#pragma once

/** @file DocumentRecoveryRecord.h @brief Detached document recovery envelope shared with Editor views. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Assets/AssetSourceIdentity.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/Sha256.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Horo::Editor {
    /** @brief Shared checksum-protected recovery envelope; payload uses the document's sole source codec. */
    struct DocumentRecoveryRecord final {
        Assets::AssetId asset;
        DocumentOpenKey document;
        Assets::AssetId sessionOwner;
        std::uint64_t sessionGeneration{};
        std::uint64_t revision{};
        std::uint64_t capturedAtUnixSeconds{};
        Assets::AssetSourceIdentity acceptedSource;
        Sha256Digest state;
        std::vector<std::byte> payload;
        [[nodiscard]] bool operator==(const DocumentRecoveryRecord &) const = default;
    };
}  // namespace Horo::Editor
