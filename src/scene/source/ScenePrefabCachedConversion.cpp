#include "Horo/Scene/SceneRuntimeConversion.h"

#include "Horo/Prefab/PrefabErrors.h"

#include <new>

namespace Horo::SceneSource {
    /** @copydoc ConvertSceneSourceToRuntime */
    Result<Runtime::RuntimeSceneDefinition> ConvertSceneSourceToRuntime(
        const SceneSourceView &document, const Runtime::SceneDefinitionId sceneId, const Runtime::SceneDefinitionRevision revision,
        const Prefab::PrefabSourceResolverSnapshot &resolver, const Prefab::PrefabLimitProfile &limits, Prefab::PrefabExpansionCache &cache,
        const ScenePrefabCachedConversionOptions &options) {
        try {
            auto projection = BuildScenePrefabProjection(document, resolver, limits, cache, options.cancellation, options.schemas);
            if (projection.HasError())
                return Result<Runtime::RuntimeSceneDefinition>::Failure(projection.ErrorValue());
            auto definition = ConvertScenePrefabProjectionToRuntime(document, sceneId, revision, projection.Value(),
                                                                    {resolver, limits, options.schemas}, options.triggerBinding);
            if (options.cancellation.IsCancellationRequested())
                return Result<Runtime::RuntimeSceneDefinition>::Failure(MakeError(Prefab::PrefabErrors::Cancelled));
            return definition;
        } catch (const std::bad_alloc &) {
            return Result<Runtime::RuntimeSceneDefinition>::Failure(MakeError(Prefab::PrefabErrors::ExpansionCacheAllocationFailed));
        }
    }
}  // namespace Horo::SceneSource
