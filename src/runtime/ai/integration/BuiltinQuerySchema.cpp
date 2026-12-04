#include "Horo/AI/BuiltinQuerySchema.h"

#include "BuiltinQueryDescriptorIds.h"
#include "Horo/AI/AIErrors.h"

#include <utility>

namespace Horo::AI {
    namespace {
        using namespace Detail::PointQuery;

        QueryGeneratorDescriptor DescribeAuthoredPointGenerator(const QueryDescriptorOrigin origin, const QueryItemTypeId item) {
            QueryGeneratorDescriptor descriptor{.id = QueryGeneratorId::Create(AuthoredPointGenerator).Value(),
                                                .origin = origin,
                                                .outputItemType = item,
                                                .outputItemVersion = LatticeVersion};
            descriptor.properties.reserve(MaximumBuiltinAuthoredQueryPoints);
            for (std::size_t index = 0; index < MaximumBuiltinAuthoredQueryPoints; ++index)
                descriptor.properties.emplace_back(AuthoredPointProperty(index), QueryPropertyKind::CanonicalBytes, index == 0, PointBytes);
            return descriptor;
        }

        /** @brief Supplies the capturable native location alternatives for a point stage. */
        QueryContextChoice PointCenterChoice(std::span<const QueryContextDescriptor> additional) {
            QueryContextChoice choice{.property = QueryPropertyId::Create(PointCenter).Value()};
            choice.options.reserve(NativePointCenters.size() + additional.size());
            for (const auto kind : NativePointCenters)
                choice.options.emplace_back(BuiltinQueryContextId(kind), LatticeVersion);
            for (const auto &descriptor : additional)
                choice.options.emplace_back(descriptor.id, QueryVersionRange{descriptor.origin.version, descriptor.origin.version});
            return choice;
        }
    }  // namespace

    /** @copydoc BuiltinQueryContextId */
    QueryContextId BuiltinQueryContextId(const BuiltinQueryContext kind) {
        if (kind >= BuiltinQueryContext::Count)
            return {};
        return QueryContextId::Create(Detail::BuiltinQueryContextBase + static_cast<std::uint64_t>(kind)).Value();
    }

    /** @copydoc BuiltinQueryContextDescriptors */
    std::array<QueryContextDescriptor, 6> BuiltinQueryContextDescriptors() {
        std::array<QueryContextDescriptor, 6> descriptors{};
        const auto origin = Detail::BuiltinQueryContextOrigin();
        for (std::size_t index = 0; index < descriptors.size(); ++index)
            descriptors[index] = {.id = BuiltinQueryContextId(static_cast<BuiltinQueryContext>(index)),
                                  .origin = origin,
                                  .maximumPayloadBytes = EnvironmentQuerySchemaLimits::CanonicalBytes};
        return descriptors;
    }

    /** @copydoc DescribeBuiltinPerceptionQuery */
    BuiltinPerceptionQueryDescriptors DescribeBuiltinPerceptionQuery() {
        using namespace Detail::PerceptionQuery;
        const auto origin = NativeOrigin();
        const auto item = QueryItemTypeId::Create(Actor).Value();
        return {.item = {.id = item, .origin = origin, .kind = QueryItemKind::Actor},
                .generator = {.id = QueryGeneratorId::Create(Generator).Value(),
                              .origin = origin,
                              .outputItemType = item,
                              .outputItemVersion = Version},
                .test = {.id = QueryTestId::Create(ConfidenceTest).Value(),
                         .origin = origin,
                         .inputItemType = item,
                         .inputItemVersion = Version,
                         .properties = {{QueryPropertyId::Create(CurrentlySensed).Value(), QueryPropertyKind::Boolean, true}}}};
    }

    /** @copydoc CaptureBuiltinQuerySchema */
    Result<QuerySchemaRegistry> CaptureBuiltinQuerySchema() {
        return CaptureBuiltinQuerySchema({});
    }

    /** @copydoc CaptureBuiltinQuerySchema(std::span<const QueryContextDescriptor>) */
    Result<QuerySchemaRegistry> CaptureBuiltinQuerySchema(std::span<const QueryContextDescriptor> locationContexts) {
        return CaptureBuiltinQuerySchema(locationContexts, {});
    }

    Result<QuerySchemaRegistry> CaptureBuiltinQuerySchema(std::span<const QueryContextDescriptor> locationContexts,
                                                          std::span<const QueryTestDescriptor> gameplayTests) {
        using namespace Detail::PointQuery;
        using enum QueryPropertyKind;
        if (gameplayTests.size() > EnvironmentQuerySchemaLimits::Tests)
            return Result<QuerySchemaRegistry>::Failure(MakeError(AIErrors::EnvironmentQueryLimitExceeded));
        if (locationContexts.size() > EnvironmentQuerySchemaLimits::DescriptorContexts - NativePointCenters.size())
            return Result<QuerySchemaRegistry>::Failure(MakeError(AIErrors::EnvironmentQueryLimitExceeded));
        const auto origin = BuiltinOrigin();
        const auto item = QueryItemTypeId::Create(PointItem).Value();
        auto perception = DescribeBuiltinPerceptionQuery();
        const std::array items{QueryItemTypeDescriptor{.id = item, .origin = origin, .kind = QueryItemKind::Point}, perception.item};
        const auto builtin = BuiltinQueryContextDescriptors();
        std::vector<QueryContextDescriptor> contexts(builtin.begin(), builtin.end());
        contexts.insert(contexts.end(), locationContexts.begin(), locationContexts.end());
        const auto centers = PointCenterChoice(locationContexts);
        const std::array generators{QueryGeneratorDescriptor{.id = QueryGeneratorId::Create(LatticeGenerator).Value(),
                                                             .origin = origin,
                                                             .outputItemType = item,
                                                             .outputItemVersion = LatticeVersion,
                                                             .properties =
                                                                 {{QueryPropertyId::Create(StepMillimeters).Value(), Unsigned64, true},
                                                                  {QueryPropertyId::Create(OuterSteps).Value(), Unsigned64, true},
                                                                  {QueryPropertyId::Create(InnerSteps).Value(), Unsigned64, false},
                                                                  {QueryPropertyId::Create(PointCenter).Value(), Unsigned64, false}},
                                                             .contextChoice = centers},
                                    DescribeAuthoredPointGenerator(origin, item),
                                    QueryGeneratorDescriptor{
                                        .id = QueryGeneratorId::Create(NavigationSurfaceGenerator).Value(),
                                        .origin = origin,
                                        .outputItemType = item,
                                        .outputItemVersion = LatticeVersion,
                                        .contexts = {{BuiltinQueryContextId(NativePointCenters.front()), LatticeVersion}},
                                        .properties = {{QueryPropertyId::Create(NavigationSurfaceRadius).Value(), Unsigned64, true},
                                                       {QueryPropertyId::Create(NavigationSurfaceMaximum).Value(), Unsigned64, true}},
                                    },
                                    std::move(perception.generator)};
        const std::array tests{QueryTestDescriptor{
                                   .id = QueryTestId::Create(PointDistanceTest).Value(),
                                   .origin = origin,
                                   .inputItemType = item,
                                   .inputItemVersion = LatticeVersion,
                                   .properties = {{QueryPropertyId::Create(DistanceRadius).Value(), Unsigned64, true},
                                                  {QueryPropertyId::Create(DistancePreferNearer).Value(), Boolean, true},
                                                  {QueryPropertyId::Create(DistanceScoreWeight).Value(), Unsigned64, false},
                                                  {QueryPropertyId::Create(PointCenter).Value(), Unsigned64, false},
                                                  {QueryPropertyId::Create(DistanceScoreCurve).Value(), Unsigned64, false},
                                                  {QueryPropertyId::Create(DistanceScoreDirection).Value(), Unsigned64, false},
                                                  {QueryPropertyId::Create(DistanceScoreThreshold).Value(), Float64, false}},
                                   .contextChoice = centers,
                               },
                               QueryTestDescriptor{
                                   .id = QueryTestId::Create(PointVisibilityTest).Value(),
                                   .origin = origin,
                                   .inputItemType = item,
                                   .inputItemVersion = LatticeVersion,
                                   .contexts = {{BuiltinQueryContextId(BuiltinQueryContext::QuerierLocation), LatticeVersion}},
                                   .properties = {{QueryPropertyId::Create(VisibilityChannel).Value(), CanonicalBytes, true, 16}},
                               },
                               QueryTestDescriptor{
                                   .id = QueryTestId::Create(PointNavigationTest).Value(),
                                   .origin = origin,
                                   .inputItemType = item,
                                   .inputItemVersion = LatticeVersion,
                                   .contexts = {{BuiltinQueryContextId(BuiltinQueryContext::QuerierLocation), LatticeVersion}},
                                   .properties = {{QueryPropertyId::Create(NavigationMaximumScoredCost).Value(), Float64, false},
                                                  {QueryPropertyId::Create(NavigationScoreWeight).Value(), Unsigned64, false}},
                               },
                               std::move(perception.test)};
        if (gameplayTests.empty())
            return QuerySchemaRegistry::Capture({items, contexts, generators, tests});
        std::vector<QueryTestDescriptor> allTests(tests.begin(), tests.end());
        allTests.insert(allTests.end(), gameplayTests.begin(), gameplayTests.end());
        return QuerySchemaRegistry::Capture({items, contexts, generators, allTests});
    }
}  // namespace Horo::AI
