#pragma once

/** @file ScenePrefabProjection.h
 * @brief Resolves authored scene placements into detached prefab inspection values.
 */
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Prefab/PrefabDebugSnapshot.h"
#include "Horo/Prefab/PrefabExpansionCache.h"
#include "Horo/Prefab/PrefabSourceResolver.h"
#include "Horo/Prefab/PrefabValueOverrides.h"
#include "Horo/Prefab/PrefabValueSnapshot.h"
#include "Horo/Scene/SceneSource.h"

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Horo::SceneSource {
    /** @brief Detached result for one authored placement; failures retain the original repairable reference. */
    struct ScenePrefabInstanceProjection final {
        ScenePrefabInstance authored;
        std::optional<Prefab::EffectivePrefabCandidate> expanded;
        std::optional<Error> failure;
        std::optional<Prefab::PrefabValueOverrideSet> rebasedValues;      /**< Repairable rebase evidence, never runtime component data. */
        std::shared_ptr<const Prefab::PrefabValueSnapshot> valueSnapshot; /**< Bounded immutable value/default/diff/origin inspection. */
        std::optional<Error> valueInspectionFailure; /**< Read-only inspection failure never rejects an otherwise valid source expansion. */
        Sha256Digest schemaRevision;                 /**< Exact copied schema context used for value resolution. */
        bool stale{false};                           /**< Retained expansion requires explicit re-resolution before publication. */
        std::optional<Prefab::PrefabDebugSnapshot> debugSnapshot; /**< Bounded detached inspection captured during preparation. */
        std::optional<Error> debugCaptureFailure; /**< Inspection failure never changes canonical expansion/publication success. */
        bool debugCaptureOmitted{false};          /**< Shared scene inspection row budget exhausted before this placement. */

        /** @brief Reports whether the retained candidate matches its inspected publication. @return True for a complete current candidate.
         */
        [[nodiscard]] bool IsSynchronized() const noexcept {
            return expanded.has_value() && !failure && !stale;
        }

        /** @brief Reports unresolved required content. @return True when this placement failed resolution. */
        [[nodiscard]] bool IsBroken() const noexcept {
            return failure.has_value();
        }
    };

    /** @brief Complete immutable-by-convention projection owned by the calling document or cook operation. */
    struct ScenePrefabProjection final {
        std::vector<ScenePrefabInstanceProjection> instances;
        /** @brief Reports unresolved placements. @return True when at least one required placement failed. */
        [[nodiscard]] bool HasBrokenInstances() const noexcept;
    };

    /**
     * @brief Resolves every placement using the single Prefab-domain resolver without source I/O or activation.
     * @param document Borrowed coherent authored values; retained only for this call.
     * @param resolver Exact immutable source snapshot.
     * @param schemas Explicit owned schema metadata borrowed synchronously; null preserves unavailable property intent.
     * @param limits Captured bounded prefab policy.
     * @return Owned projection including typed errors and authored references for failed placements.
     */
    [[nodiscard]] Result<ScenePrefabProjection> BuildScenePrefabProjection(const SceneSourceView &document,
                                                                           const Prefab::PrefabSourceResolverSnapshot &resolver,
                                                                           const Prefab::PrefabLimitProfile &limits,
                                                                           const Prefab::PrefabValueSchemaSnapshot *schemas = nullptr);

    /**
     * @brief Uses the owner cache for complete equivalent-to-fresh prefab candidates before ordinary Scene conversion.
     * @param document Coherent authored values borrowed only during this call.
     * @param resolver Exact immutable source publication. @param limits Complete captured expansion policy.
     * @param cache Calling document/cook owner's bounded cache, accessed only on its owning thread.
     * @param schemas Immutable schema metadata borrowed only for this call.
     * @param cancellation Cooperative token checked between placements and before result publication.
     * @return Owned projection or cancellation/capacity failure; individual malformed sources retain repairable errors.
     */
    [[nodiscard]] Result<ScenePrefabProjection> BuildScenePrefabProjection(const SceneSourceView &document,
                                                                           const Prefab::PrefabSourceResolverSnapshot &resolver,
                                                                           const Prefab::PrefabLimitProfile &limits,
                                                                           Prefab::PrefabExpansionCache &cache,
                                                                           const CancellationToken &cancellation = {},
                                                                           const Prefab::PrefabValueSchemaSnapshot *schemas = nullptr);

    /**
     * @brief Marks retained projections stale after affected source/resource publications without replacing their evidence.
     * @param projection Owned retained placements, updated on their owner's thread.
     * @param current Current immutable resolver publication.
     * @param changedAssets Complete intervening publication identities, including ordinary resources.
     * @param limits Bounded revision inspection policy.
     * @details Staleness remains sticky until rebuilding the projection; authored references remain available for repair.
     */
    void InvalidateScenePrefabProjection(ScenePrefabProjection &projection, const Prefab::PrefabSourceResolverSnapshot &current,
                                         std::span<const Assets::AssetId> changedAssets, const Prefab::PrefabLimitProfile &limits);
}  // namespace Horo::SceneSource
