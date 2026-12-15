#pragma once

/** @file SequenceAssetPublication.h @brief Registered sequence creation and independent duplication. */

#include "Horo/Application/ProjectAssetImportCommitter.h"
#include "Horo/Cinematic/SequenceAsset.h"

namespace Horo::Editor {
    inline constexpr std::string_view SequenceSourceType = "core.sequence";

    /** @brief Issue new asset and sequence identities while retaining authored lane identities and external dependencies. */
    [[nodiscard]] Result<Application::PreparedAuthoredProjectAssetBatch> PrepareSequencePublication(
        const std::filesystem::path &root, const std::filesystem::path &destination, Assets::AssetId id, Cinematic::SequenceAssetData data);

    /** @brief Load the exact registered source under the same schema ceilings as the editor. */
    [[nodiscard]] Result<Cinematic::SequenceAsset> ReadSequenceCopySource(const DurableFileSystem &files,
                                                                          const std::filesystem::path &source, Assets::AssetId expected);
}  // namespace Horo::Editor
