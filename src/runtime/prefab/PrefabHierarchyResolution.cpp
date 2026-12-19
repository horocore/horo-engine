#include "Horo/Prefab/PrefabHierarchyOverrides.h"

#include <algorithm>
#include <map>
#include <new>

namespace Horo::Prefab {
    namespace {
        using Expansion = Result<EffectivePrefabCandidate>;
        using Members = std::map<LocalObjectId, const ResolvedPrefabObject *>;

        /** @brief Validate only the outer topology. Payloads and inner scopes stay with their original qualified identities. */
        Result<PrefabDocument> OuterTree(const EffectivePrefabCandidate &source, Members &members, const PrefabLimitProfile &limits) {
            PrefabDocumentData tree{.projectVersion = source.Revision().rootSource.projectVersion, .assetId = source.RootAsset()};
            for (const auto &member : source.Objects()) {
                if (!member.key.object.NestedInstanceScope().empty())
                    continue;
                const auto &node = member.object;
                members.emplace(node.localId, &member);
                tree.objects.push_back({.localId = node.localId, .parentLocalId = node.parentLocalId, .name = node.name});
            }
            return PrefabDocument::Create(std::move(tree), limits);
        }

        ExpandedPrefabObjectKey Key(PrefabInstanceId instance, LocalObjectId id) {
            return {instance, PrefabObjectAddress::Create({}, id).Value()};
        }

        ResolvedPrefabObject ResolveChild(const PrefabObjectNode &child, const Members &members, const EffectivePrefabCandidate &source) {
            const auto instance = source.Objects().front().key.instance;
            ResolvedPrefabObject object;
            if (const auto found = members.find(child.localId); found != members.end()) {
                object = *found->second;
                object.object.parentLocalId = child.parentLocalId;
            } else {
                object.sourcePrefab = source.RootAsset();
                object.key = Key(instance, child.localId);
                object.object = child;
                object.effectiveLocalTransform = child.localTransform;
            }
            if (child.parentLocalId)
                object.parent = Key(instance, *child.parentLocalId);
            return object;
        }

        /** @brief Reject slot aliases and removal of a live mount point, never transplant a nested occurrence. */
        bool AppendNested(std::vector<ResolvedPrefabObject> &objects, const EffectivePrefabCandidate &source) {
            const auto outerCount = objects.size();
            const auto contains = [&](LocalObjectId id) {
                return std::ranges::any_of(std::span(objects).first(outerCount), [id](const auto &member) {
                    return member.object.localId == id;
                });
            };
            for (const auto &member : source.Objects()) {
                const auto scope = member.key.object.NestedInstanceScope();
                if (scope.empty())
                    continue;
                if (contains(scope.front()) || (member.parent && member.parent->object.NestedInstanceScope().empty() &&
                                                !contains(member.parent->object.SourceObject())))
                    return false;
                objects.push_back(member);
            }
            return true;
        }
    }  // namespace

    /** @brief Only validated placement edits may publish a hierarchy-bound candidate. */
    class PrefabHierarchyResolver final {
    public:
        static EffectivePrefabCandidate Publish(const EffectivePrefabCandidate &source, std::vector<ResolvedPrefabObject> objects,
                                                std::span<const PrefabHierarchyDelta> changes) {
            EffectivePrefabCandidate result{source.RootAsset(), source.Revision(), std::move(objects), {}, source.Metrics()};
            result.hierarchy_.assign(changes.begin(), changes.end());
            return result;
        }
    };

    /** @copydoc ResolvePrefabHierarchyOverrides */
    Result<EffectivePrefabCandidate> ResolvePrefabHierarchyOverrides(const EffectivePrefabCandidate &source, PrefabInstanceId instance,
                                                                     std::span<const PrefabHierarchyDelta> changes,
                                                                     const PrefabLimitProfile &limits,
                                                                     const CancellationToken &cancellation) {
        try {
            if (source.Objects().empty() || source.Objects().front().key.instance != instance || !source.HierarchyOverrides().empty() ||
                source.ValueOverridesDigest() != Sha256Digest{})
                return Expansion::Failure(MakeError(PrefabErrors::OverrideSourceStale));
            if (cancellation.IsCancellationRequested())
                return Expansion::Failure(MakeError(PrefabErrors::Cancelled));
            const auto maximum = limits.Policy().maximumObjectCount;
            if (source.Objects().size() > maximum || changes.size() > 2 * maximum ||
                changes.size() > limits.Policy().maximumOverrideRecords)
                return Expansion::Failure(MakeError(PrefabErrors::WorkBudgetExceeded));
            if (changes.empty())
                return Expansion::Success(source);
            for (const auto &edit : changes)
                if (const auto *add = std::get_if<AddPrefabChild>(&edit.action); add && add->name.size() > MaximumPrefabObjectNameBytes)
                    return Expansion::Failure(MakeError(PrefabErrors::WorkBudgetExceeded));
            Members members;
            const auto original = OuterTree(source, members, limits);
            if (original.HasError())
                return Expansion::Failure(original.ErrorValue());
            const PrefabHierarchyOverrides edits{source.RootAsset(), instance, {changes.begin(), changes.end()}};
            const auto tree = PreparePrefabHierarchyOverrides(original.Value(), instance, edits, limits, cancellation);
            if (tree.HasError())
                return Expansion::Failure(tree.ErrorValue());
            const auto total = source.Objects().size() - members.size() + tree.Value().Data().objects.size();
            if (total > maximum)
                return Expansion::Failure(MakeError(PrefabErrors::ObjectCountExceeded));
            std::vector<ResolvedPrefabObject> objects;
            objects.reserve(total);
            for (const auto &child : tree.Value().Data().objects)
                objects.push_back(ResolveChild(child, members, source));
            if (!AppendNested(objects, source))
                return Expansion::Failure(MakeError(PrefabErrors::OverrideConflict));
            if (cancellation.IsCancellationRequested())
                return Expansion::Failure(MakeError(PrefabErrors::Cancelled));
            return Expansion::Success(PrefabHierarchyResolver::Publish(source, std::move(objects), changes));
        } catch (const std::bad_alloc &) {
            return Expansion::Failure(MakeError(PrefabErrors::ExpansionCacheAllocationFailed));
        }
    }
}  // namespace Horo::Prefab
