#pragma once
/** @file EnvironmentQueryAuthoring.h
 * @brief Typed settings and native source operations for Environment Query authoring.
 */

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
    /** @brief Maximum bounded radius of the supported native point lattice in steps. */
    inline constexpr std::uint32_t MaximumQueryLatticeOuterSteps = 31;

    /** @brief Horizontal square or annulus sampled on an exact millimeter lattice. */
    struct QueryPointLattice final {
        std::uint32_t stepMillimeters{};
        std::uint32_t outerSteps{};
        std::optional<std::uint32_t> innerSteps; /**< Absent for a square; present for a closed annulus. */
        QueryContextId center;                   /**< An invalid identity selects the registered default. */
    };

    /** @brief Authored response over the distance stage's fixed zero-to-radius range. */
    struct QueryDistanceScoreResponse final {
        QueryScoreCurve curve{QueryScoreCurve::Linear};
        QueryScoreDirection direction{QueryScoreDirection::Lower};
        double threshold{0.5};

        /**
         * @brief Checks the selector values and canonical threshold for the selected curve.
         * @return Whether the curve, direction and threshold can be applied.
         */
        [[nodiscard]] bool IsValid() const noexcept;
        bool operator==(const QueryDistanceScoreResponse &) const noexcept = default;
    };

    /** @brief Filters point candidates by distance and optionally ranks the survivors. */
    struct QueryPointDistanceTest final {
        std::uint32_t radiusMillimeters{};
        bool preferNearer{};          /**< Legacy scoring opt-in. The default response prefers nearer points. */
        std::uint32_t scoreWeight{1}; /**< Positive relative weight when nearest-first scoring is enabled. */
        QueryContextId center;        /**< An invalid identity selects the registered default. */
        QueryDistanceScoreResponse response;
    };

    /** @brief Stable location choice and its optional provider-owned authoring label. */
    struct QueryPointContextOption final {
        QueryContextId id;
        std::string displayName;
    };

    /** @brief Existing distance stage and its editable controls, keyed by durable identity. */
    struct QueryPointDistanceStageSettings final {
        QueryStageId stage;
        QueryPointDistanceTest test;
        std::vector<QueryPointContextOption> centers; /**< Available authored choices in registered order. */
    };

    /** @brief Editable Physics stage using the canonical project collision channel identity. */
    struct QueryPointVisibilityStageSettings final {
        QueryStageId stage;
        std::array<std::uint8_t, 16> channel;
    };

    /** @brief Editable Navigation stage with an optional positive traversal cost ceiling for ranking. */
    struct QueryPointNavigationStageSettings final {
        QueryStageId stage;
        std::optional<double> maximumScoredCost;
        std::uint32_t scoreWeight{1};
    };

    /** @brief Samples at most one projected point per reachable polygon in a bounded neighborhood. */
    struct QueryNavigationSurfaceSettings final {
        std::uint32_t radiusMillimeters{};
        std::uint32_t maximumCandidates{};
    };

    /** @brief Monostate selects the regular lattice controls. */
    using AlternatePointGenerator = std::variant<std::monostate, std::vector<Math::WorldCoordinate64>, QueryNavigationSurfaceSettings>;

    /** @brief Editable native point generator and its existing tests. */
    struct BuiltinPointQuerySettings final {
        QueryPointLattice lattice;
        std::uint32_t maximumResults{};
        std::vector<QueryPointDistanceStageSettings> distanceTests; /**< Admitted semantic execution order. */
        std::vector<QueryPointContextOption> latticeCenters;        /**< Available generator choices in registered order. */
        std::optional<QueryPointVisibilityStageSettings> visibility;
        std::optional<QueryPointNavigationStageSettings> navigation;
        AlternatePointGenerator alternateGenerator;
    };

    /** @brief Which captured Perception observations can become scored actors. */
    enum class QueryPerceptionMatch : std::uint8_t {
        Remembered,
        CurrentlySensed,
    };

    /** @brief Editable native Perception query policy. */
    struct BuiltinPerceptionQuerySettings final {
        QueryPerceptionMatch match{QueryPerceptionMatch::CurrentlySensed};
        std::uint32_t maximumResults{8};
    };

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
