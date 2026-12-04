#include "Horo/Assets/AssetArchive.h"
#include "Horo/Assets/AssetCookOutput.h"

#include <algorithm>
#include <utility>

namespace Horo::Assets {
    /** @copydoc BuildAssetArchive */
    Result<std::vector<std::uint8_t>> BuildAssetArchive(const DurableFileSystem &files, const AssetChunkPlan &plan,
                                                        const AssetCookGeneration &generation, const AssetArchiveLimits &limits) {
        const AssetCookLimits cookCeilings;
        const AssetCookLimits cookLimits{.maximumArtifactBytes = std::min(limits.maximumAssetBytes, cookCeilings.maximumArtifactBytes),
                                         .maximumAssets = std::min(limits.maximumAssets, cookCeilings.maximumAssets)};
        auto contents = ReadCookGenerationContents(files, generation, limits.maximumArchiveBytes, cookLimits);
        if (contents.HasError())
            return Result<std::vector<std::uint8_t>>::Failure(contents.ErrorValue());
        auto generationContents = std::move(contents).Value();
        std::vector<AssetArchiveInput> inputs;
        inputs.reserve(generationContents.entries.size());
        for (std::size_t i = 0; i < generationContents.entries.size(); ++i)
            inputs.emplace_back(generationContents.entries[i].assetId, std::move(generationContents.artifacts[i]));
        return BuildAssetArchive(plan, generation.target, inputs, limits);
    }
}  // namespace Horo::Assets
