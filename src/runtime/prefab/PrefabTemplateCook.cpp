#include "Horo/Prefab/PrefabTemplateCook.h"

#include "Horo/Assets/AssetRegistrySnapshot.h"
#include "Horo/Prefab/PrefabAssetDependencyClosure.h"

#include <algorithm>
#include <utility>

namespace Horo::Prefab {
    namespace {
        /** @brief Reject stale inputs and oversized work before resolving objects or staging dependency roles. */
        [[nodiscard]] Result<void> ValidateCookRequest(const PrefabSourceResolverSnapshot &sources,
                                                       const Assets::AssetRegistrySnapshot &registry, std::size_t resourceCount,
                                                       const AssetCookTargetId &target, const PrefabLimitProfile &limits,
                                                       const PrefabTemplateCookOptions &options) {
            if (options.cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(PrefabErrors::Cancelled));
            if (!target.IsValid())
                return Result<void>::Failure(MakeError(AssetCookTargetErrors::Invalid));
            if (!sources.DependencyGraph().SharesPublication(registry))
                return Result<void>::Failure(MakeError(PrefabErrors::ResolutionStale));
            if (resourceCount > limits.Policy().maximumReferencedAssets || resourceCount > options.resourceLimits.maximumAssets)
                return Result<void>::Failure(MakeError(PrefabErrors::ReferenceCountExceeded));
            // Repeated roles merge in the closure, but each still requires projection work and staging.
            if (options.projectedResourceDependencies.size() > limits.MaximumExpansionWorkItems())
                return Result<void>::Failure(MakeError(PrefabErrors::WorkBudgetExceeded));
            return Result<void>::Success();
        }

        /** @brief Admits exactly one captured canonical resource and computes its
         * actual full-envelope digest. */
        [[nodiscard]] Result<CookedPrefabDependency> ResourceDependency(const Assets::AssetDependency &node,
                                                                        const std::span<const PrefabTemplateCookResource> resources,
                                                                        const AssetCookTargetId &target,
                                                                        const Assets::AssetCookLimits &resourceLimits) {
            const PrefabTemplateCookResource *found{};
            for (const auto &resource : resources) {
                if (resource.asset != node.id)
                    continue;
                if (found != nullptr)
                    return Result<CookedPrefabDependency>::Failure(MakeError(PrefabErrors::DependencyGraphInvalid));
                found = &resource;
            }
            if (found == nullptr)
                return Result<CookedPrefabDependency>::Failure(MakeError(PrefabErrors::DependencyUnavailable));
            auto envelope = Assets::DecodeCookedArtifact(found->artifact, resourceLimits);
            if (envelope.HasError())
                return Result<CookedPrefabDependency>::Failure(envelope.ErrorValue());
            if (envelope.Value().id != node.id || envelope.Value().type != node.expectedType || envelope.Value().target != target)
                return Result<CookedPrefabDependency>::Failure(MakeError(PrefabErrors::DependencyGraphInvalid));
            return Result<CookedPrefabDependency>::Success({{node.id, node.expectedType}, ComputeSha256(std::as_bytes(found->artifact))});
        }

        /** @brief Uses the same validated graph to separate flattened source closure
         * from required runtime resources. */
        [[nodiscard]] Result<std::vector<CookedPrefabDependency>> Dependencies(
            const PrefabSourceResolverSnapshot &sources, const Assets::AssetRegistrySnapshot &registry, const Assets::AssetId root,
            const std::span<const PrefabTemplateCookResource> resources, const AssetCookTargetId &target, const PrefabLimitProfile &limits,
            const PrefabTemplateCookOptions &options) {
            const std::vector<PrefabDependencySource> sourceValues(sources.Sources().begin(), sources.Sources().end());
            auto graph = BuildPrefabDependencyGraph(registry, sourceValues, limits, sources.Metrics());
            if (graph.HasError())
                return Result<std::vector<CookedPrefabDependency>>::Failure(graph.ErrorValue());
            std::vector<PrefabAssetDependency> projected;
            projected.reserve(options.projectedResourceDependencies.size());
            for (const auto &role : options.projectedResourceDependencies) {
                if (options.cancellation.IsCancellationRequested())
                    return Result<std::vector<CookedPrefabDependency>>::Failure(MakeError(PrefabErrors::Cancelled));
                projected.push_back({role.id, role.expectedType, {}});
            }
            auto closure = BuildPrefabAssetDependencyClosure(registry, graph.Value(), std::span{&root, 1}, projected,
                                                             std::min<std::size_t>(limits.Policy().maximumReferencedAssets,
                                                                                   options.resourceLimits.maximumAssets),
                                                             PrefabDependencyConflictPolicy::Reject);
            if (closure.HasError())
                return Result<std::vector<CookedPrefabDependency>>::Failure(closure.ErrorValue());
            std::vector<CookedPrefabDependency> result;
            for (const auto &role : closure.Value().RuntimeDependencies()) {
                if (options.cancellation.IsCancellationRequested())
                    return Result<std::vector<CookedPrefabDependency>>::Failure(MakeError(PrefabErrors::Cancelled));
                auto dependency = ResourceDependency(role, resources, target, options.resourceLimits);
                if (dependency.HasError())
                    return Result<std::vector<CookedPrefabDependency>>::Failure(dependency.ErrorValue());
                result.push_back(std::move(dependency).Value());
            }
            if (result.size() != resources.size())
                return Result<std::vector<CookedPrefabDependency>>::Failure(MakeError(PrefabErrors::DependencyGraphInvalid));
            return Result<std::vector<CookedPrefabDependency>>::Success(std::move(result));
        }

        /** @brief Maps one resolver object to a dense slot while retaining original
         * provider payloads and provenance. */
        [[nodiscard]] Result<CookedPrefabEntity> Entity(const ResolvedPrefabObject &object,
                                                        const std::span<const ResolvedPrefabObject> preceding,
                                                        const PrefabSourceResolverSnapshot &sources) {
            CookedPrefabEntity entity;
            if (object.parent) {
                const auto parent = std::ranges::find(preceding, *object.parent, &ResolvedPrefabObject::key);
                if (parent == preceding.end())
                    return Result<CookedPrefabEntity>::Failure(MakeError(PrefabErrors::HierarchyInvalid));
                entity.parent = CookedPrefabEntitySlot{static_cast<std::uint32_t>(parent - preceding.begin())};
            }
            const auto source = std::ranges::find_if(sources.Sources(), [&object](const PrefabDependencySource &value) {
                return value.document.Data().assetId == object.sourcePrefab;
            });
            if (source == sources.Sources().end())
                return Result<CookedPrefabEntity>::Failure(MakeError(PrefabErrors::DependencyUnavailable));
            entity.localTransform = object.effectiveLocalTransform;
            entity.provenance = {object.sourcePrefab, object.key.object, source->sourceRevision.contentDigest};
            entity.members.reserve(object.object.components.size() + object.object.behaviors.size());
            for (const auto &component : object.object.components)
                entity.members.emplace_back(component);
            for (const auto &behavior : object.object.behaviors)
                entity.members.emplace_back(behavior);
            return Result<CookedPrefabEntity>::Success(std::move(entity));
        }
    }  // namespace

    namespace {
        /** @brief Transfers the same source resolver's actual entities/provenance under its one expansion budget. */
        Result<void> PopulateEntities(CookedPrefabData &data, const EffectivePrefabCandidate &candidate,
                                      const PrefabSourceResolverSnapshot &sources, const PrefabLimitProfile &limits,
                                      const CancellationToken &cancellation) {
            const auto objects = candidate.Objects();
            data.entities.reserve(objects.size());
            PrefabExpansionBudget budget(limits);
            for (std::size_t index = 0; index < objects.size(); ++index) {
                if (cancellation.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(PrefabErrors::Cancelled));
                const auto &object = objects[index];
                if (auto consumed = budget.Consume(1 + index + sources.Sources().size() + object.object.components.size() +
                                                   object.object.behaviors.size());
                    consumed.HasError())
                    return Result<void>::Failure(consumed.ErrorValue());
                auto entity = Entity(object, objects.first(index), sources);
                if (entity.HasError())
                    return Result<void>::Failure(entity.ErrorValue());
                data.entities.push_back(std::move(entity).Value());
            }
            if (cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(PrefabErrors::Cancelled));
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc CookPrefabTemplate */
    Result<CookedPrefab> CookPrefabTemplate(const PrefabSourceResolverSnapshot &sources, const Assets::AssetRegistrySnapshot &registry,
                                            const Assets::AssetId root, const std::span<const PrefabTemplateCookResource> resources,
                                            const AssetCookTargetId &target, const PrefabLimitProfile &limits,
                                            const PrefabTemplateCookOptions &options) {
        PrefabMetricOperation observation{sources.Metrics(), PrefabMetricPhase::Cook};
        auto result = [&]() {
            if (auto valid = ValidateCookRequest(sources, registry, resources.size(), target, limits, options); valid.HasError())
                return Result<CookedPrefab>::Failure(std::move(valid).ErrorValue());
            auto candidate = sources.Resolve(root, PrefabInstanceId::Create(1).Value(), limits, options.cancellation);
            if (candidate.HasError())
                return Result<CookedPrefab>::Failure(candidate.ErrorValue());
            auto dependencies = Dependencies(sources, registry, root, resources, target, limits, options);
            if (dependencies.HasError())
                return Result<CookedPrefab>::Failure(dependencies.ErrorValue());
            CookedPrefabData data{.assetId = root, .dependencies = std::move(dependencies).Value()};
            data.rootSourceRevision = candidate.Value().Revision().rootSource;
            if (auto populated = PopulateEntities(data, candidate.Value(), sources, limits, options.cancellation); populated.HasError())
                return Result<CookedPrefab>::Failure(populated.ErrorValue());
            auto encoded = CookedPrefab::Create(std::move(data), limits);
            if (encoded.HasValue() && options.cancellation.IsCancellationRequested())
                return Result<CookedPrefab>::Failure(MakeError(PrefabErrors::Cancelled));
            return encoded;
        }();
        if (result.HasError())
            observation.Fail(result.ErrorValue());
        else {
            observation.Observe(PrefabMetricItem::CookedBytes, result.Value().Bytes().size());
            observation.Observe(PrefabMetricItem::RuntimeEntities, result.Value().Data().entities.size());
            observation.Complete();
        }
        return result;
    }
}  // namespace Horo::Prefab
