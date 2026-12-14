#pragma once

/** @file EnvironmentQuerySavedSource.h @brief Shared capture of one registered saved Query source. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/Result.h"

#include <filesystem>

namespace Horo::Assets {
    class AssetCookInputSnapshot;
    class AssetRegistrySnapshot;
}  // namespace Horo::Assets

namespace Horo::Editor::EnvironmentQueryWorkspaceSource {
    /** @brief Captures a registered saved Query and its validated identity sidecar.
     * @param root Project root for contained source resolution.
     * @param registry Exact pinned publication used to resolve the source.
     * @param source Stable registered Query asset identity.
     * @return Immutable source capture or the typed capture failure.
     */
    [[nodiscard]] Result<Assets::AssetCookInputSnapshot> CaptureQuerySource(const std::filesystem::path &root,
                                                                            const Assets::AssetRegistrySnapshot &registry,
                                                                            Assets::AssetId source);
}  // namespace Horo::Editor::EnvironmentQueryWorkspaceSource
