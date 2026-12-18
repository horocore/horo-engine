#pragma once

/** @file PrefabHierarchyOverrides.h
 * @brief Instance-local hierarchy transactions over a concrete prefab source.
 */
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Prefab/PrefabDocument.h"
#include "Horo/Prefab/PrefabHierarchyOverrideTypes.h"
#include "Horo/Prefab/PrefabSourceResolver.h"

namespace Horo::Prefab {
    /** @brief Apply placement-specific topology to an immutable expansion before its value overrides.
     * @param source Clean expansion, including its qualified nested members.
     * @param instance Expected containing occurrence. @param changes Complete set of local edits.
     * @param limits Current project ceilings. @param cancellation Cooperative preparation cancellation.
     * @return Detached hierarchy or typed failure with the source untouched.
     */
    [[nodiscard]] Result<EffectivePrefabCandidate> ResolvePrefabHierarchyOverrides(const EffectivePrefabCandidate &source,
                                                                                   PrefabInstanceId instance,
                                                                                   std::span<const PrefabHierarchyDelta> changes,
                                                                                   const PrefabLimitProfile &limits,
                                                                                   const CancellationToken &cancellation = {});

    /** @brief Prepare a complete instance hierarchy without modifying the source or edit history.
     * @param source Current concrete source. Unedited siblings use their stable local ID as order key.
     * @param instance Placement being edited. Cross-instance intent is rejected.
     * @param overrides Original edits, including prior parent edges for reconciliation.
     * @param limits Captured source and override budgets.
     * @param cancellation Cooperative cancellation before candidate publication.
     * @return A detached document for this placement, or a typed rejection with all inputs retained.
     */
    [[nodiscard]] Result<PrefabDocument> PreparePrefabHierarchyOverrides(const PrefabDocument &source, PrefabInstanceId instance,
                                                                         const PrefabHierarchyOverrides &overrides,
                                                                         const PrefabLimitProfile &limits,
                                                                         const CancellationToken &cancellation = {});
}  // namespace Horo::Prefab
