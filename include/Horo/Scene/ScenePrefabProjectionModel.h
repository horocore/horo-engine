#pragma once

/** @file ScenePrefabProjectionModel.h
 * @brief Detached prefab inspection values shared with scene projection consumers.
 */
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Prefab/PrefabDebugSnapshot.h"
#include "Horo/Prefab/PrefabSourceResolver.h"
#include "Horo/Prefab/PrefabValueOverrideTypes.h"
#include "Horo/Scene/SceneSourceModel.h"

#include <memory>
#include <optional>
#include <vector>

namespace Horo::Prefab {
    class PrefabValueSnapshot;
}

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

}  // namespace Horo::SceneSource
