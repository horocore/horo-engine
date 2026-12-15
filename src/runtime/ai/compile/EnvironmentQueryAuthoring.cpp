#include "Horo/AI/EnvironmentQueryAuthoring.h"

#include "../integration/BuiltinQueryDescriptorIds.h"
#include "BuiltinQuerySourceProperties.h"
#include "Horo/AI/AIErrors.h"
#include "Horo/AI/EnvironmentQueryGameplayRegistry.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace Horo::AI::Detail::PointQuery {
    namespace {
        /** @brief Decodes the canonical signed little-endian millimeter axes. */
        Math::WorldCoordinate64 DecodeAuthoredPoint(const std::span<const std::byte> bytes) noexcept {
            std::array<std::int64_t, 3> axes{};
            for (std::size_t index = 0; index < axes.size(); ++index) {
                std::uint64_t bits{};
                for (std::size_t offset = 0; offset < PointAxisBytes; ++offset)
                    bits |= std::to_integer<std::uint64_t>(bytes[index * PointAxisBytes + offset]) << (offset * 8);
                axes[index] = std::bit_cast<std::int64_t>(bits);
            }
            return Math::WorldCoordinate64::FromMillimeters(axes[0], axes[1], axes[2]);
        }

        /** @brief Projects an admitted unsigned source property without narrowing unchecked values. */
        std::optional<std::uint32_t> UnsignedProperty(const QueryPlanStage &stage, const QueryPropertyId id,
                                                      const std::optional<std::uint32_t> whenAbsent = {}) {
            const auto entry = std::ranges::find(stage.properties, id, &QueryPropertyValue::id);
            if (entry == stage.properties.end())
                return whenAbsent;
            const auto *value = std::get_if<std::uint64_t>(&entry->value);
            if (!value || *value > std::numeric_limits<std::uint32_t>::max())
                return {};
            return static_cast<std::uint32_t>(*value);
        }

        /** @brief Preserves the legacy distance response defaults for omitted properties. */
        std::optional<QueryDistanceScoreResponse> ReadDistanceResponse(const QueryPlanStage &stage) {
            QueryDistanceScoreResponse response;
            const auto curve =
                UnsignedProperty(stage, QueryPropertyId::Create(DistanceScoreCurve).Value(), static_cast<std::uint32_t>(response.curve));
            const auto direction = UnsignedProperty(stage, QueryPropertyId::Create(DistanceScoreDirection).Value(),
                                                    static_cast<std::uint32_t>(response.direction));
            if (!curve || *curve >= static_cast<std::uint32_t>(QueryScoreCurve::Count) || !direction ||
                *direction >= static_cast<std::uint32_t>(QueryScoreDirection::Count))
                return std::nullopt;
            response.curve = static_cast<QueryScoreCurve>(*curve);
            response.direction = static_cast<QueryScoreDirection>(*direction);
            const auto threshold =
                std::ranges::find(stage.properties, QueryPropertyId::Create(DistanceScoreThreshold).Value(), &QueryPropertyValue::id);
            if (threshold != stage.properties.end()) {
                const auto *value = std::get_if<double>(&threshold->value);
                if (!value)
                    return std::nullopt;
                response.threshold = *value;
            }
            return response;
        }

        /** @brief Distinguishes an omitted cost limit from a malformed limit. */
        Result<std::optional<double>> ReadNavigationCost(const QueryPlanStage &stage) {
            const auto property =
                std::ranges::find(stage.properties, QueryPropertyId::Create(NavigationMaximumScoredCost).Value(), &QueryPropertyValue::id);
            using Cost = Result<std::optional<double>>;
            if (property == stage.properties.end())
                return Cost::Success(std::nullopt);
            const auto *cost = std::get_if<double>(&property->value);
            if (!cost || !std::isfinite(*cost) || *cost <= 0)
                return Cost::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
            return Cost::Success(*cost);
        }
    }  // namespace

    /** @copydoc CapturePointQueryAsset */
    Result<EnvironmentQueryAsset> CapturePointQueryAsset(QueryId query, QueryResultSchemaId result, std::string displayName,
                                                         QueryAssetStage generator, const std::uint32_t maximumResults) {
        const QueryResultSchema results{.id = result,
                                        .version = LatticeVersion.minimum,
                                        .itemType = QueryItemTypeId::Create(PointItem).Value(),
                                        .itemVersion = LatticeVersion,
                                        .maximumResults = maximumResults};
        return EnvironmentQueryAsset::Capture(
            {.id = query, .displayName = std::move(displayName), .result = results, .stages = {std::move(generator)}});
    }

    /** @copydoc EncodePointCenter */
    void EncodePointCenter(std::vector<QueryPropertyValue> &properties, QueryContextId center) {
        if (center.IsValid() && center != BuiltinQueryContextId(NativePointCenters.front()))
            properties.emplace_back(QueryPropertyId::Create(PointCenter).Value(), center.Value());
    }

    /** @copydoc ValidLattice */
    bool ValidLattice(const QueryPointLattice &settings) {
        return settings.stepMillimeters > 0 && settings.outerSteps <= MaximumQueryLatticeOuterSteps &&
               settings.innerSteps.value_or(0) <= settings.outerSteps;
    }

    /** @copydoc PlanLattice */
    std::optional<QueryPointLattice> PlanLattice(const QueryPlanStage &stage) {
        const auto step = UnsignedProperty(stage, QueryPropertyId::Create(StepMillimeters).Value());
        const auto outer = UnsignedProperty(stage, QueryPropertyId::Create(OuterSteps).Value());
        if (!step || !outer)
            return {};
        const auto inner = QueryPropertyId::Create(InnerSteps).Value();
        if (std::ranges::find(stage.properties, inner, &QueryPropertyValue::id) == stage.properties.end())
            return QueryPointLattice{*step, *outer, {}, stage.selectedContext};
        const auto innerValue = UnsignedProperty(stage, inner);
        if (!innerValue)
            return {};
        return QueryPointLattice{*step, *outer, *innerValue, stage.selectedContext};
    }

    /** @copydoc ReadAuthoredPoints */
    Result<std::size_t> ReadAuthoredPoints(const QueryPlanStage &stage,
                                           const std::span<Math::WorldCoordinate64, MaximumBuiltinAuthoredQueryPoints> points) {
        using Read = Result<std::size_t>;
        const auto count = stage.properties.size();
        if (count == 0 || count > points.size())
            return Read::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
        for (const auto &property : stage.properties) {
            const auto *bytes = std::get_if<std::vector<std::byte>>(&property.value);
            const auto index = property.id.Value() - AuthoredPointFirst;
            if (index >= count || !bytes || bytes->size() != PointBytes)
                return Read::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
            points[index] = DecodeAuthoredPoint(*bytes);
        }
        return Read::Success(count);
    }

    /** @copydoc ValidDistanceSettings */
    bool ValidDistanceSettings(const QueryPointDistanceTest &settings) noexcept {
        return settings.radiusMillimeters > 0 && settings.scoreWeight > 0 && settings.response.IsValid() &&
               (settings.preferNearer || settings.response == QueryDistanceScoreResponse{});
    }

    /** @copydoc ReadDistanceSettings */
    Result<QueryPointDistanceTest> ReadDistanceSettings(const QueryPlanStage &stage, const QuerySchemaRegistry &registry) {
        using Read = Result<QueryPointDistanceTest>;
        const auto *descriptor = registry.Find(stage.test);
        if (!stage.id.IsValid() || stage.kind != QueryStageKind::Test || stage.test != QueryTestId::Create(PointDistanceTest).Value() ||
            !descriptor || descriptor->origin != BuiltinOrigin())
            return Read::Failure(MakeError(AIErrors::EnvironmentQueryDescriptorUnavailable));
        const auto radius = UnsignedProperty(stage, QueryPropertyId::Create(DistanceRadius).Value());
        const auto weight =
            UnsignedProperty(stage, QueryPropertyId::Create(DistanceScoreWeight).Value(), QueryPointDistanceTest{}.scoreWeight);
        const auto scoringProperty =
            std::ranges::find(stage.properties, QueryPropertyId::Create(DistancePreferNearer).Value(), &QueryPropertyValue::id);
        const auto *scoring = scoringProperty == stage.properties.end() ? nullptr : std::get_if<bool>(&scoringProperty->value);
        const auto response = ReadDistanceResponse(stage);
        if (!radius || !weight || !scoring || !response)
            return Read::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
        const QueryPointDistanceTest settings{*radius, *scoring, *weight, stage.selectedContext, *response};
        if (!ValidDistanceSettings(settings))
            return Read::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
        return Read::Success(settings);
    }

    /** @copydoc ReadVisibilityChannel */
    std::optional<VisibilityChannelId> ReadVisibilityChannel(const QueryPlanStage &stage) {
        const auto property =
            std::ranges::find(stage.properties, QueryPropertyId::Create(VisibilityChannel).Value(), &QueryPropertyValue::id);
        const auto *bytes = property == stage.properties.end() ? nullptr : std::get_if<std::vector<std::byte>>(&property->value);
        VisibilityChannelId channel{};
        if (!bytes || bytes->size() != channel.size() || std::ranges::all_of(*bytes, [](auto value) {
            return value == std::byte{};
        }))
            return std::nullopt;
        std::ranges::transform(*bytes, channel.begin(), [](auto value) {
            return std::to_integer<std::uint8_t>(value);
        });
        return channel;
    }

    /** @copydoc ReadNavigationSettings */
    Result<QueryPointNavigationStageSettings> ReadNavigationSettings(const QueryPlanStage &stage) {
        using Settings = Result<QueryPointNavigationStageSettings>;
        const auto cost = ReadNavigationCost(stage);
        const auto weight = UnsignedProperty(stage, QueryPropertyId::Create(NavigationScoreWeight).Value(), 1);
        if (cost.HasError() || weight.value_or(0) == 0 || (!cost.Value() && *weight != 1))
            return Settings::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
        return Settings::Success({stage.id, cost.Value(), *weight});
    }

    /** @copydoc UsesNavigationSurface */
    bool UsesNavigationSurface(const EnvironmentQueryPlan &plan) noexcept {
        const auto stages = plan.Stages();
        return !stages.empty() && stages.front().generator.Value() == NavigationSurfaceGenerator;
    }

    /** @copydoc ReadNavigationSurface */
    Result<QueryNavigationSurfaceSettings> ReadNavigationSurface(const EnvironmentQueryPlan &plan, const QuerySchemaRegistry &registry) {
        using Settings = Result<QueryNavigationSurfaceSettings>;
        if (!UsesNavigationSurface(plan) || plan.ResultSchema().itemType.Value() != PointItem)
            return Settings::Failure(MakeError(AIErrors::EnvironmentQueryDescriptorUnavailable));
        const auto &stage = plan.Stages().front();
        const auto *descriptor = registry.Find(stage.generator);
        if (!descriptor || descriptor->origin != BuiltinOrigin() || descriptor->outputItemType.Value() != PointItem)
            return Settings::Failure(MakeError(AIErrors::EnvironmentQueryDescriptorUnavailable));
        const auto radius = UnsignedProperty(stage, QueryPropertyId::Create(NavigationSurfaceRadius).Value());
        const auto maximum = UnsignedProperty(stage, QueryPropertyId::Create(NavigationSurfaceMaximum).Value());
        if (radius.value_or(0) == 0 || maximum.value_or(0) == 0 || *maximum > EnvironmentQuerySchemaLimits::MaximumResults)
            return Settings::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
        return Settings::Success({*radius, *maximum});
    }
}  // namespace Horo::AI::Detail::PointQuery

namespace Horo::AI::Detail::PerceptionQuery {
    /** @copydoc UsesPerceptionGenerator */
    bool UsesPerceptionGenerator(const EnvironmentQueryPlan &plan) noexcept {
        const auto stages = plan.Stages();
        return !stages.empty() && stages.front().generator == QueryGeneratorId::Create(Generator).Value();
    }

    /** @copydoc CaptureMatch */
    Result<QueryPerceptionMatch> CaptureMatch(const EnvironmentQueryPlan &plan, const QuerySchemaRegistry &registry) {
        using Match = Result<QueryPerceptionMatch>;
        const auto stages = plan.Stages();
        if (stages.size() != 2 || !UsesPerceptionGenerator(plan) ||
            plan.ResultSchema().itemType != QueryItemTypeId::Create(Actor).Value() ||
            stages[1].test != QueryTestId::Create(ConfidenceTest).Value())
            return Match::Failure(MakeError(AIErrors::EnvironmentQueryDescriptorUnavailable));
        const auto *generator = registry.Find(stages.front().generator);
        const auto *test = registry.Find(stages[1].test);
        if (!generator || !test || generator->origin != NativeOrigin() || test->origin != NativeOrigin())
            return Match::Failure(MakeError(AIErrors::EnvironmentQueryDescriptorUnavailable));
        const auto required =
            std::ranges::find(stages[1].properties, QueryPropertyId::Create(CurrentlySensed).Value(), &QueryPropertyValue::id);
        const auto *value = required == stages[1].properties.end() ? nullptr : std::get_if<bool>(&required->value);
        if (!value)
            return Match::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
        return Match::Success(*value ? QueryPerceptionMatch::CurrentlySensed : QueryPerceptionMatch::Remembered);
    }
}  // namespace Horo::AI::Detail::PerceptionQuery

namespace Horo::AI {
    namespace {
        using namespace Detail::PointQuery;

        /** @brief Projects the installed choice list into editor-owned settings. */
        std::vector<QueryPointContextOption> PointCenterOptions(const std::optional<QueryContextChoice> &choice,
                                                                const QuerySchemaRegistry &registry) {
            std::vector<QueryPointContextOption> options;
            if (choice.has_value()) {
                options.reserve(choice->options.size());
                for (const auto &option : choice->options)
                    options.emplace_back(option.id, registry.Find(option.id)->displayName);
            }
            return options;
        }

        /** @brief Reads one supported provider into its single editable stage slot. */
        Result<bool> ReadPointProviderSettings(const QueryPlanStage &stage, const QuerySchemaRegistry &registry,
                                               BuiltinPointQuerySettings &settings) {
            using Read = Result<bool>;
            const auto provider = stage.test.Value();
            if (provider != PointVisibilityTest && provider != PointNavigationTest)
                return Read::Success(false);
            const auto *descriptor = registry.Find(stage.test);
            if (!descriptor || descriptor->origin != BuiltinOrigin())
                return Read::Failure(MakeError(AIErrors::EnvironmentQueryDescriptorUnavailable));
            if (provider == PointVisibilityTest) {
                const auto channel = ReadVisibilityChannel(stage);
                if (!channel || settings.visibility)
                    return Read::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
                settings.visibility.emplace(stage.id, *channel);
                return Read::Success(true);
            }
            const auto navigation = ReadNavigationSettings(stage);
            if (navigation.HasError() || settings.navigation)
                return Read::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
            settings.navigation = navigation.Value();
            return Read::Success(true);
        }

        /** @brief Projects the supported native generator selected by the compiled source. */
        Result<void> ReadPointGeneratorSettings(const EnvironmentQueryPlan &plan, const QuerySchemaRegistry &registry,
                                                BuiltinPointQuerySettings &settings) {
            using Read = Result<void>;
            const auto &stage = plan.Stages().front();
            const auto *descriptor = registry.Find(stage.generator);
            if (!descriptor || descriptor->origin != BuiltinOrigin() || descriptor->outputItemType.Value() != PointItem)
                return Read::Failure(MakeError(AIErrors::EnvironmentQueryDescriptorUnavailable));
            if (UsesNavigationSurface(plan)) {
                const auto surface = ReadNavigationSurface(plan, registry);
                if (surface.HasError())
                    return Read::Failure(surface.ErrorValue());
                settings.alternateGenerator = surface.Value();
                return Read::Success();
            }
            if (stage.generator.Value() == AuthoredPointGenerator) {
                std::array<Math::WorldCoordinate64, MaximumBuiltinAuthoredQueryPoints> points{};
                const auto count = ReadAuthoredPoints(stage, points);
                if (count.HasError())
                    return Read::Failure(count.ErrorValue());
                settings.alternateGenerator = std::vector<Math::WorldCoordinate64>(points.begin(), points.begin() + count.Value());
                return Read::Success();
            }
            if (stage.generator.Value() != LatticeGenerator)
                return Read::Failure(MakeError(AIErrors::EnvironmentQueryDescriptorUnavailable));
            const auto lattice = PlanLattice(stage);
            if (!lattice || !ValidLattice(*lattice))
                return Read::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
            settings.lattice = *lattice;
            settings.latticeCenters = PointCenterOptions(descriptor->contextChoice, registry);
            return Read::Success();
        }
    }  // namespace

    /** @copydoc CreateBuiltinLatticeQuery */
    Result<EnvironmentQueryAsset> CreateBuiltinLatticeQuery(QueryId query, QueryStageId stage, QueryResultSchemaId result,
                                                            std::string displayName, const QueryPointLattice &lattice,
                                                            std::uint32_t maximumResults) {
        if (!ValidLattice(lattice))
            return Result<EnvironmentQueryAsset>::Failure(MakeError(AIErrors::EnvironmentQuerySchemaInvalid));
        QueryAssetStage generator{.id = stage,
                                  .kind = QueryStageKind::Generator,
                                  .generator = QueryGeneratorId::Create(LatticeGenerator).Value(),
                                  .descriptorVersion = LatticeVersion,
                                  .properties = {{QueryPropertyId::Create(StepMillimeters).Value(), std::uint64_t{lattice.stepMillimeters}},
                                                 {QueryPropertyId::Create(OuterSteps).Value(), std::uint64_t{lattice.outerSteps}}}};
        if (lattice.innerSteps)
            generator.properties.push_back({QueryPropertyId::Create(InnerSteps).Value(), std::uint64_t{*lattice.innerSteps}});
        EncodePointCenter(generator.properties, lattice.center);
        return CapturePointQueryAsset(query, result, std::move(displayName), std::move(generator), maximumResults);
    }

    /** @copydoc ReadBuiltinPointQuerySettings */
    Result<BuiltinPointQuerySettings> ReadBuiltinPointQuerySettings(const EnvironmentQueryAsset &asset,
                                                                    const QuerySchemaRegistry &registry) {
        using Settings = Result<BuiltinPointQuerySettings>;
        const auto plan = EnvironmentQueryPlan::Compile(asset, registry);
        if (plan.HasError())
            return Settings::Failure(plan.ErrorValue());
        const auto stages = plan.Value().Stages();
        BuiltinPointQuerySettings settings{.maximumResults = asset.ResultSchema().maximumResults};
        const auto generator = ReadPointGeneratorSettings(plan.Value(), registry, settings);
        if (generator.HasError())
            return Settings::Failure(generator.ErrorValue());
        settings.distanceTests.reserve(stages.size() - 1);
        for (const auto &stage : stages.subspan(1)) {
            const auto provider = ReadPointProviderSettings(stage, registry, settings);
            if (provider.HasError())
                return Settings::Failure(provider.ErrorValue());
            const auto *descriptor = registry.Find(stage.test);
            if (provider.Value() || (descriptor && IsGameplayPointTest(*descriptor)))
                continue;
            const auto distance = ReadDistanceSettings(stage, registry);
            if (distance.HasError())
                return Settings::Failure(distance.ErrorValue());
            settings.distanceTests.emplace_back(stage.id, distance.Value(), PointCenterOptions(descriptor->contextChoice, registry));
        }
        return Settings::Success(std::move(settings));
    }

    /** @copydoc ReadBuiltinPerceptionQuerySettings */
    Result<BuiltinPerceptionQuerySettings> ReadBuiltinPerceptionQuerySettings(const EnvironmentQueryAsset &source,
                                                                              const QuerySchemaRegistry &registry) {
        using Settings = Result<BuiltinPerceptionQuerySettings>;
        const auto plan = EnvironmentQueryPlan::Compile(source, registry);
        if (plan.HasError())
            return Settings::Failure(plan.ErrorValue());
        const auto match = Detail::PerceptionQuery::CaptureMatch(plan.Value(), registry);
        if (match.HasError())
            return Settings::Failure(match.ErrorValue());
        return Settings::Success({match.Value(), source.ResultSchema().maximumResults});
    }
}  // namespace Horo::AI
