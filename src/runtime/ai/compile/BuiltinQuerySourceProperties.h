#pragma once

/** @file BuiltinQuerySourceProperties.h @brief Native source property rules shared by authoring and execution. */

#include "Horo/AI/BuiltinQuerySchema.h"
#include "Horo/AI/EnvironmentQueryAuthoring.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Horo::AI::Detail::PointQuery {
    /** @brief Captures a detached asset with a native point result and the supplied generator. */
    [[nodiscard]] Result<EnvironmentQueryAsset> CapturePointQueryAsset(QueryId query, QueryResultSchemaId result, std::string displayName,
                                                                       QueryAssetStage generator, std::uint32_t maximumResults);

    /** @brief Omits the default location so its authored wire representation remains canonical. */
    void EncodePointCenter(std::vector<QueryPropertyValue> &properties, QueryContextId center);

    /** @brief Admits a lattice with a nonzero step and bounded square or annular dimensions. */
    [[nodiscard]] bool ValidLattice(const QueryPointLattice &settings);

    /** @brief Decodes the retained plan properties without narrowing unchecked lattice values. */
    [[nodiscard]] std::optional<QueryPointLattice> PlanLattice(const QueryPlanStage &stage);

    /** @brief Reads the dense canonical authored point sequence into caller-owned scratch storage.
     * @return Count of decoded points or a typed schema error. The caller publishes the scratch only on success.
     */
    [[nodiscard]] Result<std::size_t> ReadAuthoredPoints(const QueryPlanStage &stage,
                                                         std::span<Math::WorldCoordinate64, MaximumBuiltinAuthoredQueryPoints> points);

    /** @brief Admits a distance filter and an optional bounded scoring response. */
    [[nodiscard]] bool ValidDistanceSettings(const QueryPointDistanceTest &settings) noexcept;

    /** @brief Reads the native distance descriptor and the exact authored settings for its stage. */
    [[nodiscard]] Result<QueryPointDistanceTest> ReadDistanceSettings(const QueryPlanStage &stage, const QuerySchemaRegistry &registry);

    /** @brief Canonical project identity of one Physics visibility channel. */
    using VisibilityChannelId = std::array<std::uint8_t, 16>;

    /** @brief Reads the exact nonzero Physics channel identity. */
    [[nodiscard]] std::optional<VisibilityChannelId> ReadVisibilityChannel(const QueryPlanStage &stage);

    /** @brief Reads the Navigation traversal filter and its optional scoring limit. */
    [[nodiscard]] Result<QueryPointNavigationStageSettings> ReadNavigationSettings(const QueryPlanStage &stage);

    /** @brief Checks whether the plan selects the native Navigation surface generator. */
    [[nodiscard]] bool UsesNavigationSurface(const EnvironmentQueryPlan &plan) noexcept;

    /** @brief Reads the surface bounds from the installed native generator descriptor. */
    [[nodiscard]] Result<QueryNavigationSurfaceSettings> ReadNavigationSurface(const EnvironmentQueryPlan &plan,
                                                                               const QuerySchemaRegistry &registry);
}  // namespace Horo::AI::Detail::PointQuery

namespace Horo::AI::Detail::PerceptionQuery {
    /** @brief Checks whether the plan selects the native perceived-entity generator. */
    [[nodiscard]] bool UsesPerceptionGenerator(const EnvironmentQueryPlan &plan) noexcept;

    /** @brief Resolves the match policy from the exact native generator and confidence test descriptors. */
    [[nodiscard]] Result<QueryPerceptionMatch> CaptureMatch(const EnvironmentQueryPlan &plan, const QuerySchemaRegistry &registry);
}  // namespace Horo::AI::Detail::PerceptionQuery
