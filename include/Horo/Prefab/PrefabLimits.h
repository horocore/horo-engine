#pragma once

/**
 * @file PrefabLimits.h
 * @brief Project prefab policy, derived expansion budget and the hard ceilings they enforce.
 */

#include "Horo/Foundation/Result.h"
#include "Horo/Prefab/PrefabHardLimits.h"

#include <cstddef>
#include <utility>

namespace Horo::Prefab {
    /**
     * @brief Portable project policy. Every value may lower, but never raise, its engine hard ceiling.
     *
     * Source, expanded and cooked byte limits are intentionally independent. Expanded object and
     * component limits also bound source documents, so source admission cannot exceed later stages.
     * Project Settings persistence and UI projection are owned by their application-layer workflow.
     */
    struct PrefabProjectPolicy final {
        std::size_t maximumHierarchyDepth{PrefabHardLimits::SourceHierarchyDepth};
        std::size_t maximumObjectCount{PrefabHardLimits::SourceObjectCount};
        std::size_t maximumSourcePayloadBytes{PrefabHardLimits::SourcePayloadBytes};
        std::size_t maximumExpandedPayloadBytes{PrefabHardLimits::ExpandedPayloadBytes};
        std::size_t maximumCookedPayloadBytes{PrefabHardLimits::CookedPayloadBytes};
        std::size_t maximumComponentsPerObject{PrefabHardLimits::ComponentsPerObject};
        std::size_t maximumReferencedAssets{PrefabHardLimits::ReferencedAssets};
        std::size_t maximumDirectNestedPlacements{PrefabHardLimits::DirectNestedPlacements};
        std::size_t maximumVariantInheritanceDepth{PrefabHardLimits::VariantInheritanceDepth};
        std::size_t maximumNestedPrefabDepth{PrefabHardLimits::NestedPrefabDepth};
        std::size_t maximumOverrideRecords{PrefabHardLimits::OverrideRecords};
        std::size_t maximumConflictAndOrphanRecords{PrefabHardLimits::ConflictAndOrphanRecords};
        std::size_t maximumPropertyPathSegments{PrefabHardLimits::PropertyPathSegments};
        std::size_t maximumOverrideValueBytes{PrefabHardLimits::OverrideValueBytes};
        std::size_t maximumOverrideSetBytes{PrefabHardLimits::OverrideSetBytes};
        std::size_t maximumBindingSlots{PrefabHardLimits::BindingSlots};
        std::size_t maximumBindingUses{PrefabHardLimits::BindingUses};
        std::size_t maximumInstanceBindings{PrefabHardLimits::InstanceBindings};
        std::size_t maximumRuntimeSpawnDepth{PrefabHardLimits::RuntimeSpawnDepth};

        [[nodiscard]] bool operator==(const PrefabProjectPolicy &) const noexcept = default;
    };

    /** @brief Immutable validated policy captured by authoring, resolution, cook and runtime operations. */
    class PrefabLimitProfile final {
    public:
        /**
         * @brief Validates a complete project policy and derives its finite expansion work budget.
         * @param policy Candidate project-owned policy.
         * @return Owned immutable profile, or LimitProfileInvalid before any operation activates.
         */
        [[nodiscard]] static Result<PrefabLimitProfile> Create(PrefabProjectPolicy policy);

        /** @brief Returns the captured project policy. @return Borrowed immutable policy. */
        [[nodiscard]] const PrefabProjectPolicy &Policy() const noexcept;
        /**
         * @brief Returns the checked derived maximum work items for one expansion candidate.
         * @return Sum of object, component, graph-edge, dependency, override-path and binding work ceilings.
         */
        [[nodiscard]] std::size_t MaximumExpansionWorkItems() const noexcept;

    private:
        PrefabLimitProfile(PrefabProjectPolicy policy, const std::size_t maximumExpansionWorkItems) noexcept
            : policy_(std::move(policy)), maximumExpansionWorkItems_(maximumExpansionWorkItems) {}

        PrefabProjectPolicy policy_;
        std::size_t maximumExpansionWorkItems_{};
    };

    /** @brief Operation-local derived work counter; it owns no project or runtime state. */
    class PrefabExpansionBudget final {
    public:
        /** @brief Creates a fresh budget from one already validated immutable profile. @param profile Captured profile. */
        explicit PrefabExpansionBudget(const PrefabLimitProfile &profile) noexcept;
        PrefabExpansionBudget(const PrefabExpansionBudget &) = delete;
        PrefabExpansionBudget &operator=(const PrefabExpansionBudget &) = delete;
        /** @brief Transfers the only remaining-work authority and empties the source budget. */
        PrefabExpansionBudget(PrefabExpansionBudget &&other) noexcept;
        /** @brief Replaces this authority with the source authority and empties the source budget. */
        PrefabExpansionBudget &operator=(PrefabExpansionBudget &&other) noexcept;

        /**
         * @brief Charges bounded expansion work before performing it.
         * @param workItems Number of object/component/edge/override/binding items about to be processed.
         * @return Success, or WorkBudgetExceeded without changing the remaining budget.
         */
        [[nodiscard]] Result<void> Consume(std::size_t workItems);
        /** @brief Returns unconsumed work capacity. @return Remaining work items. */
        [[nodiscard]] std::size_t Remaining() const noexcept;

    private:
        std::size_t remaining_{};
    };
}  // namespace Horo::Prefab
