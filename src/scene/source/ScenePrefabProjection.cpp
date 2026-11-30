#include "Horo/Scene/ScenePrefabProjection.h"

#include "Horo/Prefab/PrefabErrors.h"
#include "ScenePrefabProjectionContext.h"

#include <algorithm>
#include <new>
#include <utility>

namespace Horo::SceneSource {
    using Detail::AddInstanceContext;

    /** @copydoc ScenePrefabProjection::HasBrokenInstances */
    bool ScenePrefabProjection::HasBrokenInstances() const noexcept {
        return std::ranges::any_of(instances, &ScenePrefabInstanceProjection::IsBroken);
    }

    /** @copydoc BuildScenePrefabProjection */
    Result<ScenePrefabProjection> BuildScenePrefabProjection(const SceneSourceView &document,
                                                             const Prefab::PrefabSourceResolverSnapshot &resolver,
                                                             const Prefab::PrefabLimitProfile &limits,
                                                             const Prefab::PrefabValueSchemaSnapshot *schemas) {
        ScenePrefabProjection projection;
        Detail::ScenePrefabDebugCaptureBudget debugBudget;
        projection.instances.reserve(document.prefabInstances.size());
        for (const ScenePrefabInstance &instance : document.prefabInstances) {
            ScenePrefabInstanceProjection entry{.authored = instance};
            if (auto candidate = resolver.Resolve(instance.sourcePrefab.Asset(), instance.instanceId, limits); candidate.HasError()) {
                Error error = std::move(candidate).ErrorValue();
                AddInstanceContext(error, entry);
                entry.failure = std::move(error);
            } else
                entry.expanded = std::move(candidate).Value();
            Detail::ApplyInstanceValues(entry, schemas, limits, debugBudget);
            projection.instances.push_back(std::move(entry));
        }
        return Result<ScenePrefabProjection>::Success(std::move(projection));
    }

    /** @copydoc InvalidateScenePrefabProjection */
    void InvalidateScenePrefabProjection(ScenePrefabProjection &projection, const Prefab::PrefabSourceResolverSnapshot &current,
                                         const std::span<const Assets::AssetId> changedAssets, const Prefab::PrefabLimitProfile &limits) {
        for (auto &entry : projection.instances) {
            if (!entry.expanded || entry.stale)
                continue;
            const auto inspected =
                current.ValidateRevisionPublication(entry.expanded->RootAsset(), entry.expanded->Revision(), changedAssets, limits);
            if (inspected.HasError()) {
                entry.stale = true;
                entry.failure = inspected.ErrorValue();
                AddInstanceContext(*entry.failure, entry);
            }
        }
    }

    /** @copydoc BuildScenePrefabProjection */
    Result<ScenePrefabProjection> BuildScenePrefabProjection(const SceneSourceView &document,
                                                             const Prefab::PrefabSourceResolverSnapshot &resolver,
                                                             const Prefab::PrefabLimitProfile &limits, Prefab::PrefabExpansionCache &cache,
                                                             const CancellationToken &cancellation,
                                                             const Prefab::PrefabValueSchemaSnapshot *schemas) {
        try {
            if (document.prefabInstances.size() > limits.Policy().maximumObjectCount)
                return Result<ScenePrefabProjection>::Failure(MakeError(Prefab::PrefabErrors::ObjectCountExceeded));
            ScenePrefabProjection projection;
            Detail::ScenePrefabDebugCaptureBudget debugBudget;
            projection.instances.reserve(document.prefabInstances.size());
            for (const auto &instance : document.prefabInstances) {
                if (cancellation.IsCancellationRequested())
                    return Result<ScenePrefabProjection>::Failure(MakeError(Prefab::PrefabErrors::Cancelled));
                ScenePrefabInstanceProjection entry{.authored = instance};
                if (auto candidate = cache.Resolve(resolver, instance.sourcePrefab.Asset(), instance.instanceId, limits, cancellation);
                    candidate.HasError()) {
                    entry.failure = candidate.ErrorValue();
                    AddInstanceContext(*entry.failure, entry);
                } else
                    entry.expanded = *candidate.Value();
                Detail::ApplyInstanceValues(entry, schemas, limits, debugBudget, cancellation);
                projection.instances.push_back(std::move(entry));
            }
            if (cancellation.IsCancellationRequested())
                return Result<ScenePrefabProjection>::Failure(MakeError(Prefab::PrefabErrors::Cancelled));
            return Result<ScenePrefabProjection>::Success(std::move(projection));
        } catch (const std::bad_alloc &) {
            return Result<ScenePrefabProjection>::Failure(MakeError(Prefab::PrefabErrors::ExpansionCacheAllocationFailed));
        }
    }
}  // namespace Horo::SceneSource
