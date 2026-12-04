#pragma once

/** @file AssetImportReason.h @brief Provenance reason recorded by an asset import transaction. */

#include <cstdint>

namespace Horo::Assets {
    /** @brief Reason recorded for the most recent import transaction. */
    enum class AssetImportReason : std::uint8_t {
        InitialImport,
        ManualReimport,
        SourceChanged,
        ImporterChanged,
        ModuleChanged,
    };
}  // namespace Horo::Assets
