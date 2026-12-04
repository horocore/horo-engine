#pragma once

/** @file AssetRegistrySnapshot.h @brief Immutable asset registry reads and captured source identities. */

#include "Horo/Assets/AssetRegistryReadSnapshot.h"
#include "Horo/Foundation/Paths.h"

namespace Horo::Assets {
    /** @brief One validated source asset and its committed identity sidecar. */
    struct AssetRecord {
        AssetId id;
        AssetTypeId type;
        ProjectPath sourcePath;
        ProjectPath metadataPath;
    };
}  // namespace Horo::Assets
