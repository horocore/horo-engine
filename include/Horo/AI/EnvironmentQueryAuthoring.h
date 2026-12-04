#pragma once
/** @file EnvironmentQueryAuthoring.h
 * @brief Typed settings and native source operations for Environment Query authoring.
 */

#include "Horo/AI/EnvironmentQueryAuthoringValues.h"
#include "Horo/AI/EnvironmentQueryScoring.h"
#include "Horo/AI/LatticeQueryAuthoringFactory.h"
#include "Horo/Math/WorldCoordinate64.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Horo::AI {
    /**
     * @brief Constructs one initial source through the installed point-lattice provider's typed wire contract.
     * @param query Stable authoring-issued query identity. @param stage Stable stage identity.
     * @param result Stable result schema identity. @param displayName Authored UTF-8 query label.
     * @param lattice Explicit typed user-selected grid or ring settings. @param maximumResults Maximum published ranked results.
     * @return A validated immutable source, or a typed lattice/schema error. Source capture performs no reads or writes.
     */
    [[nodiscard]] Result<EnvironmentQueryAsset> CreateBuiltinLatticeQuery(QueryId query, QueryStageId stage, QueryResultSchemaId result,
                                                                          std::string displayName, const QueryPointLattice &lattice,
                                                                          std::uint32_t maximumResults);

    /** @brief Decodes built-in settings for an admitted point query. Registered gameplay tests remain in the source.
     * @param asset Saved or draft query. @param registry Exact installed descriptor catalog.
     * @return The typed editable settings, or a refusal that preserves unsupported source bytes.
     */
    [[nodiscard]] Result<BuiltinPointQuerySettings> ReadBuiltinPointQuerySettings(const EnvironmentQueryAsset &asset,
                                                                                  const QuerySchemaRegistry &registry);

    /** @brief Reads editable settings only when the native Perception source shape is validated.
     * @param source Exact authored source. @param registry Installed descriptor registry.
     * @return Typed settings or a descriptor/source error.
     */
    [[nodiscard]] Result<BuiltinPerceptionQuerySettings> ReadBuiltinPerceptionQuerySettings(const EnvironmentQueryAsset &source,
                                                                                            const QuerySchemaRegistry &registry);
}  // namespace Horo::AI
