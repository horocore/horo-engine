#include "Horo/Prefab/PrefabHierarchyOverrides.h"

#include "Horo/Prefab/PrefabErrors.h"

#include <algorithm>
#include <map>
#include <new>
#include <utility>

namespace Horo::Prefab {
    namespace {
        using Candidate = Result<PrefabDocument>;
        using Changes = std::map<LocalObjectId, const PrefabHierarchyDelta *>;

        Result<Changes> IndexChanges(const PrefabHierarchyOverrides &overrides, const PrefabLimitProfile &limits) {
            const auto &policy = limits.Policy();
            using Index = Result<Changes>;
            // A valid batch can replace every old child once. Charge a stable logical record size
            // (identity, order, action, parent, transform and length), independent of the host ABI.
            constexpr std::size_t recordBytes = 64;
            if (overrides.changes.size() > policy.maximumObjectCount * 2 || overrides.changes.size() > policy.maximumOverrideRecords ||
                overrides.changes.size() > policy.maximumOverrideSetBytes / recordBytes)
                return Index::Failure(MakeError(PrefabErrors::WorkBudgetExceeded));
            auto remaining = policy.maximumOverrideSetBytes - overrides.changes.size() * recordBytes;
            Changes changes;
            for (const auto &delta : overrides.changes) {
                if (delta.child.IsRoot() || delta.action.valueless_by_exception() || !changes.emplace(delta.child, &delta).second)
                    return Index::Failure(MakeError(PrefabErrors::OverrideInvalid));
                if (const auto *addition = std::get_if<AddPrefabChild>(&delta.action)) {
                    const auto size = addition->name.size();
                    if (size > MaximumPrefabObjectNameBytes || size > policy.maximumOverrideValueBytes || size > remaining)
                        return Index::Failure(MakeError(PrefabErrors::WorkBudgetExceeded));
                    remaining -= size;
                }
            }
            return Index::Success(std::move(changes));
        }

        struct Entry final {
            PrefabObjectNode node;
            std::uint64_t order;
            std::vector<LocalObjectId> children;
        };

        using Hierarchy = std::map<LocalObjectId, Entry>;

        Result<void> ApplyChange(Hierarchy &nodes, const PrefabHierarchyDelta &change) {
            const auto id = change.child;
            auto current = nodes.find(id);
            if (const auto *addition = std::get_if<AddPrefabChild>(&change.action)) {
                if (current != nodes.end())
                    return Result<void>::Failure(MakeError(PrefabErrors::OverrideConflict));
                nodes.emplace(id, Entry{{id, addition->parent, addition->name, addition->transform}, change.orderKey, {}});
                return Result<void>::Success();
            }
            if (current == nodes.end())
                return Result<void>::Failure(MakeError(PrefabErrors::OverrideOrphan));
            auto &entry = current->second;
            const auto *move = std::get_if<MovePrefabChild>(&change.action);
            const auto expected = move ? move->expectedParent : std::get<RemovePrefabChild>(change.action).expectedParent;
            if (entry.node.parentLocalId != expected)
                return Result<void>::Failure(MakeError(PrefabErrors::OverrideConflict));
            if (move) {
                entry.node.parentLocalId = move->parent;
                entry.order = change.orderKey;
            } else {
                nodes.erase(current);
            }
            return Result<void>::Success();
        }

        /** @brief Link only after applying all edits, so a new parent can occur later in the input. */
        Result<void> LinkChildren(Hierarchy &nodes, const PrefabDocumentData &source) {
            for (const auto &[id, entry] : nodes) {
                if (!entry.node.parentLocalId)
                    continue;
                auto parent = nodes.find(*entry.node.parentLocalId);
                if (parent == nodes.end())
                    return Result<void>::Failure(MakeError(PrefabErrors::OverrideOrphan));
                parent->second.children.push_back(id);
            }
            if (source.composition) {
                for (const auto &mount : source.composition->nestedPlacements)
                    if (nodes.contains(mount.placementLocalId) || !nodes.contains(mount.parentLocalId.value_or(LocalObjectId{})))
                        return Result<void>::Failure(MakeError(PrefabErrors::OverrideConflict));
            }
            return Result<void>::Success();
        }

        /** @brief A single parent per child makes every cycle unreachable from the immutable root. */
        Candidate Publish(Hierarchy &nodes, PrefabDocumentData data, const PrefabLimitProfile &limits,
                          const CancellationToken &cancellation) {
            if (auto linked = LinkChildren(nodes, data); linked.HasError())
                return Candidate::Failure(linked.ErrorValue());
            std::vector<LocalObjectId> pending{LocalObjectId{}};
            data.objects.clear();
            data.objects.reserve(nodes.size());
            while (!pending.empty()) {
                if (cancellation.IsCancellationRequested())
                    return Candidate::Failure(MakeError(PrefabErrors::Cancelled));
                auto &entry = nodes.at(pending.back());
                pending.pop_back();
                data.objects.push_back(std::move(entry.node));
                std::ranges::sort(entry.children, {}, [&](const LocalObjectId id) {
                    return std::pair{nodes.at(id).order, id};
                });
                pending.insert(pending.end(), entry.children.rbegin(), entry.children.rend());
            }
            if (data.objects.size() != nodes.size())
                return Candidate::Failure(MakeError(PrefabErrors::OverrideConflict));
            return PrefabDocument::Create(std::move(data), limits);
        }
    }  // namespace

    /** @copydoc PreparePrefabHierarchyOverrides */
    Result<PrefabDocument> PreparePrefabHierarchyOverrides(const PrefabDocument &source, PrefabInstanceId instance,
                                                           const PrefabHierarchyOverrides &overrides, const PrefabLimitProfile &limits,
                                                           const CancellationToken &cancellation) {
        try {
            if (cancellation.IsCancellationRequested())
                return Candidate::Failure(MakeError(PrefabErrors::Cancelled));
            if (!instance.IsValid() || instance != overrides.instance || source.Data().assetId != overrides.asset ||
                source.Data().objects.empty())
                return Candidate::Failure(MakeError(PrefabErrors::OverrideInvalid));
            if (auto valid = source.ValidateLimits(limits); valid.HasError())
                return Candidate::Failure(valid.ErrorValue());
            if (overrides.changes.empty())
                return Candidate::Success(source);
            auto changes = IndexChanges(overrides, limits);
            if (changes.HasError())
                return Candidate::Failure(changes.ErrorValue());
            auto data = source.Data();
            Hierarchy nodes;
            for (auto &object : data.objects) {
                const auto id = object.localId;
                nodes.emplace(id, Entry{std::move(object), id.value, {}});
            }
            for (const auto &[id, change] : changes.Value()) {
                if (auto applied = ApplyChange(nodes, *change); applied.HasError())
                    return Candidate::Failure(applied.ErrorValue());
            }
            if (nodes.size() > limits.Policy().maximumObjectCount)
                return Candidate::Failure(MakeError(PrefabErrors::ObjectCountExceeded));
            return Publish(nodes, std::move(data), limits, cancellation);
        } catch (const std::bad_alloc &) {
            return Candidate::Failure(MakeError(PrefabErrors::ExpansionCacheAllocationFailed));
        }
    }
}  // namespace Horo::Prefab
