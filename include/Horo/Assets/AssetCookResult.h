#pragma once

/** @file AssetCookResult.h @brief Published asset generation and cook result values. */

#include "Horo/Foundation/AssetCookTargetId.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"

#include <cstddef>
#include <filesystem>
#include <optional>

namespace Horo::Assets {
    /**
     * @brief A published immutable cooked generation resolved from current.json.
     */
    struct AssetCookGeneration {
        AssetCookTargetId target;             /**< Target this generation was cooked for. */
        Sha256Digest manifestDigest;          /**< SHA-256 of the manifest.json bytes. */
        std::filesystem::path generationRoot; /**< Absolute path to the generation directory. */
        std::size_t artifactCount{};          /**< Number of artifacts in this generation. */
        std::optional<Error> durabilityError; /**< Current pointer committed, but subsequent durability confirmation failed. */
    };

    /**
     * @brief Aggregate result of one cook operation.
     */
    struct AssetCookReport {
        AssetCookGeneration generation; /**< Published generation. */
        std::size_t totalAssets{};      /**< Total assets in the registry snapshot. */
        std::size_t cookedAssets{};     /**< Assets cooked on this run (misses). */
        std::size_t cacheHits{};        /**< Assets served from cache. */
    };
}  // namespace Horo::Assets
