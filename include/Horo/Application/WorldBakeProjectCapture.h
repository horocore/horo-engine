#pragma once

/** @file WorldBakeProjectCapture.h
 * @brief Owned project inputs for offline World Bake and validation.
 */
#include "Horo/Assets/AssetDependency.h"
#include "Horo/Foundation/AssetCookTargetId.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Prefab/PrefabLimits.h"
#include "Horo/Runtime/Scene/SceneCellSchemas.h"
#include "Horo/Scene/TriggerVolumeBinding.h"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace Horo {
    class DurableFileSystem;
}

namespace Horo::Network {
    class ReplicationMetadataCapture;
}

namespace Horo::Prefab {
    class PrefabSourceResolverSnapshot;
    class PrefabValueSchemaSnapshot;
}  // namespace Horo::Prefab

namespace Horo::Application {
    /** @brief Exact project and schema publication, independent of operation and runtime generations. */
    struct WorldBakeProjectFence final {
        Assets::AssetId project;
        std::uint64_t revision{};
        Sha256Digest schemas;
        std::uint64_t registryRevision{}; /**< Exact asset catalog publication captured independently from project/schema state. */
        Sha256Digest replication;         /**< Independent actual inert replication capture; zero only when absent. */
        [[nodiscard]] auto operator<=>(const WorldBakeProjectFence &) const noexcept = default;
    };

    /** @brief Verified dependency evidence captured by the Assets host, including transitive edges. */
    struct WorldBakeDependency final {
        Assets::AssetDependency asset;
        Sha256Digest digest;
        std::uint64_t revision{};
        std::vector<Assets::AssetId> dependencies;
    };

    /** @brief Committed Assets source and root access capability explicitly selected by the host. */
    struct WorldBakeDependencySource final {
        std::filesystem::path targetRoot;
        AssetCookTargetId target;
        std::shared_ptr<const DurableFileSystem> files;
    };

    /** @brief Owned project inputs and immutable provider snapshots for one capture. */
    struct WorldBakeProjectCapture final {
        WorldBakeProjectFence fence;
        Sha256Digest settings;
        std::vector<Runtime::SceneCellComponentSchema> components;
        std::vector<Runtime::SceneCellBehaviorSchema> behaviors;
        std::vector<WorldBakeDependency> dependencies;
        std::optional<WorldBakeDependencySource>
            dependencySource; /**< Alternative to already captured evidence; resolved on the I/O lane. */
        std::optional<SceneSource::TriggerVolumeConversionContext> triggers;
        std::shared_ptr<const Prefab::PrefabSourceResolverSnapshot> prefabs;
        std::shared_ptr<const Prefab::PrefabValueSchemaSnapshot> prefabSchemas;
        std::optional<Prefab::PrefabLimitProfile> prefabLimits;
        /** @brief Deep engine-owned metadata that survives module retirement. */
        std::shared_ptr<const Network::ReplicationMetadataCapture> replication;
    };

    /** @brief Both modes convert, cook and qualify the world; only Bake can replace the published output. */
    enum class WorldBakeMode : std::uint8_t {
        Bake,
        Validate
    };
}  // namespace Horo::Application
