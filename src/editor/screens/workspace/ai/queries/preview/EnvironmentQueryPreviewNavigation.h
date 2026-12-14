#pragma once

#include "Horo/AI/AIIdentity.h"
#include "Horo/AI/EnvironmentQueryAuthoringValues.h"
#include "Horo/AI/EnvironmentQueryScoring.h"
#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Math/WorldCoordinate64.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"

#include <filesystem>
#include <functional>
#include <span>
#include <vector>

namespace Horo {
    class CancellationToken;
}

namespace Horo::AI {
    struct QueryGeneratorProvenance;
}

namespace Horo::Runtime {
    class RuntimeSceneDefinition;
    class RuntimeSceneView;
}  // namespace Horo::Runtime

namespace Horo::Editor {
    struct EnvironmentQueryPreviewNavigationRequest final {
        const std::filesystem::path &root;
        Assets::AssetId sceneAsset;
        const Runtime::RuntimeSceneDefinition &definition;
        const Runtime::RuntimeSceneView &scene;
        Runtime::EntityRef querier;
        Math::WorldCoordinate64 start;
        AI::QueryStageId stage;
    };

    /** @brief Detaches authoring path work from the pinned Scene without opening a live Navigation caller. */
    struct EnvironmentQueryPreviewNavigation final {
        static constexpr std::size_t MaximumPaths = 32;
        using Evaluate =
            std::function<Result<std::vector<AI::QueryTestSample>>(std::span<const Math::WorldCoordinate64>, const CancellationToken &)>;

        /** @brief Sampled points and optional path evaluator from the same immutable provider. */
        struct SurfaceSamples final {
            std::vector<Math::WorldCoordinate64> points;
            std::size_t invalidCoordinates{};
            Evaluate paths;
        };

        using SampleSurface = std::function<Result<SurfaceSamples>(AI::QueryNavigationSurfaceSettings, AI::QueryGeneratorProvenance, bool,
                                                                   const CancellationToken &)>;

        /** @brief Detached work from the same admitted authoring Scene and cooked generation. */
        struct Captured final {
            Evaluate paths;
            SampleSurface surface;
        };

        std::function<Result<Captured>(const EnvironmentQueryPreviewNavigationRequest &)> capture;
    };
}  // namespace Horo::Editor
