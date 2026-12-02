#pragma once

/** @file DecisionGraphLayoutStorage.h @brief Canonical Decision sidecar capture, encoding and merge. */

#include "DecisionGraphLayoutTypes.h"
#include "Horo/Assets/AssetId.h"
#include "Horo/Assets/AssetSourceIdentity.h"
#include "Horo/Foundation/Result.h"

#include <filesystem>
#include <span>

namespace Horo::Editor {
    inline constexpr std::size_t MaximumDecisionLayoutBytes = 128U * 1024U;

    /** @brief Accepted canonical disk identity and immutable placement source. */
    struct DecisionGraphLayoutCapture final {
        Assets::AssetSourceIdentity accepted;
        DecisionGraphLayout layout;
    };

    /** @brief Resolves the paired canonical authoring metadata path. */
    [[nodiscard]] std::filesystem::path DecisionLayoutPath(const std::filesystem::path &source);
    /** @brief Reads bounded placement metadata pinned to both durable source identities. */
    [[nodiscard]] Result<DecisionGraphLayoutCapture> CaptureDecisionLayout(const std::filesystem::path &root,
                                                                           const std::filesystem::path &source, Assets::AssetId asset,
                                                                           AI::DecisionGraphAssetId graph);
    /** @brief Encodes one canonical layout independently of runtime graph bytes. */
    [[nodiscard]] Result<std::vector<std::byte>> EncodeDecisionLayout(const DecisionGraphLayout &layout, Assets::AssetId asset,
                                                                      AI::DecisionGraphAssetId graph);
    /** @brief Validates layout bytes with the same codec used for the registered sidecar. */
    [[nodiscard]] Result<DecisionGraphLayout> DecodeDecisionLayout(std::span<const std::byte> bytes, Assets::AssetId asset,
                                                                   AI::DecisionGraphAssetId graph);

    /** @brief Combines non-overlapping edits and removals by stable node identity, or reports a conflict. */
    [[nodiscard]] Result<DecisionGraphLayout> MergeDecisionLayouts(const DecisionGraphLayout &base, const DecisionGraphLayout &draft,
                                                                   const DecisionGraphLayout &disk);
}  // namespace Horo::Editor
