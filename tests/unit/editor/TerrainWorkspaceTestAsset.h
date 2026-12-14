#pragma once

#include "Horo/Foundation/Platform.h"
#include "editor/screens/workspace/terrain/assets/TerrainAssetFormat.h"

#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace Horo::Editor::Tests {
    inline constexpr std::string_view TerrainWorkspaceAssetPath = "assets/land.horoasset";

    /** @brief Stable imported terrain identity used by both workspace and viewport tests. */
    inline Assets::AssetId TerrainWorkspaceAssetId() {
        return Assets::AssetId::Parse("00000000-0000-0000-0000-000000000001").Value();
    }

    /** @brief Seed the same tracked RAW source and historical importer settings for both terrain test hosts. */
    inline std::filesystem::path WriteTerrainWorkspaceAsset(const std::filesystem::path &root, DurableFileSystem &files,
                                                            const Assets::AssetImporterContribution &contribution) {
        const auto terrain = root / std::filesystem::path{TerrainWorkspaceAssetPath};
        std::filesystem::create_directories(terrain.parent_path());
        const std::vector<std::uint8_t> zeros(9 * 9 * 4);
        REQUIRE(files.WriteDurable(terrain, std::as_bytes(std::span(zeros))).HasValue());
        Assets::AssetImportMetadata metadata;
        metadata.assetId = TerrainWorkspaceAssetId();
        metadata.assetType = Assets::AssetTypeId::Parse("core.terrain").Value();
        metadata.importerContributionId = contribution.contributionId;
        metadata.importerVersion = contribution.version;
        metadata.importerPackageId = contribution.packageId;
        metadata.importerModuleId = contribution.moduleId;
        metadata.importerModuleVersion = contribution.moduleVersion;
        metadata.absoluteSourcePath = root / "original.terrainraw";
        metadata.sourceExtension = "terrainraw";
        metadata.sourceHash = Assets::HashAssetImportSource(zeros);
        metadata.sourceByteSize = zeros.size();
        metadata.importedAtUtc = "2026-10-31T00:00:00.000Z";
        metadata.importSettings = {{"settings.terrain-width", "9"},          {"settings.terrain-height", "9"},
                                   {"settings.terrain-spacing-x", "1"},      {"settings.terrain-spacing-z", "1"},
                                   {"settings.terrain-origin-x", "4000000"}, {"settings.terrain-origin-z", "-3000000"},
                                   {"settings.terrain-crs", "EPSG:32632"}};
        const auto serialized = Assets::SerializeAssetImportMetadata(metadata);
        REQUIRE(serialized.HasValue());
        auto sidecar = terrain;
        sidecar += ".horo";
        REQUIRE(files.WriteDurable(sidecar, std::as_bytes(std::span(serialized.Value()))).HasValue());
        return terrain;
    }
}  // namespace Horo::Editor::Tests
