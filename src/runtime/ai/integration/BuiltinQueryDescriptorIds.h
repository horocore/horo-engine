#pragma once

#include "Horo/AI/BuiltinQuerySchema.h"

namespace Horo::AI::Detail {
    inline constexpr std::uint64_t BuiltinQueryContextBase = 0x484f524f00010000ULL;

    /** @brief Identifies the provider that owns all built-in context descriptors. */
    inline QueryDescriptorOrigin BuiltinQueryContextOrigin() {
        return {.kind = QueryDescriptorSourceKind::Native,
                .provider = QueryProviderId::Create(BuiltinQueryContextBase).Value(),
                .version = 1};
    }
}  // namespace Horo::AI::Detail

namespace Horo::AI::Detail::PointQuery {
    // Stable native contribution identities are shared by descriptor capture, initial authoring and dispatch.
    inline constexpr std::uint64_t LatticeProvider = 0x484f524f00020000ULL;
    inline constexpr std::uint64_t PointItem = LatticeProvider + 1;
    inline constexpr std::uint64_t LatticeGenerator = LatticeProvider + 2;
    inline constexpr std::uint64_t StepMillimeters = LatticeProvider + 3;
    inline constexpr std::uint64_t OuterSteps = LatticeProvider + 4;
    inline constexpr std::uint64_t InnerSteps = LatticeProvider + 5;
    inline constexpr QueryVersionRange LatticeVersion{1, 1};
    inline constexpr std::uint64_t PointDistanceTest = LatticeProvider + 6;
    inline constexpr std::uint64_t DistanceRadius = LatticeProvider + 7;
    inline constexpr std::uint64_t DistancePreferNearer = LatticeProvider + 8;
    inline constexpr std::uint64_t DistanceScoreWeight = LatticeProvider + 9;
    inline constexpr std::uint64_t PointCenter = LatticeProvider + 10;
    inline constexpr std::uint64_t PointVisibilityTest = LatticeProvider + 11;
    inline constexpr std::uint64_t VisibilityChannel = LatticeProvider + 12;
    inline constexpr std::uint64_t PointNavigationTest = LatticeProvider + 13;
    inline constexpr std::uint64_t NavigationMaximumScoredCost = LatticeProvider + 14;
    inline constexpr std::uint64_t NavigationScoreWeight = LatticeProvider + 15;
    inline constexpr std::uint64_t AuthoredPointGenerator = LatticeProvider + 16;
    inline constexpr std::uint64_t AuthoredPointFirst = LatticeProvider + 17;
    inline constexpr std::uint64_t NavigationSurfaceGenerator = AuthoredPointFirst + MaximumBuiltinAuthoredQueryPoints;
    inline constexpr std::uint64_t NavigationSurfaceRadius = NavigationSurfaceGenerator + 1;
    inline constexpr std::uint64_t NavigationSurfaceMaximum = NavigationSurfaceGenerator + 2;
    inline constexpr std::uint64_t DistanceScoreCurve = NavigationSurfaceMaximum + 1;
    inline constexpr std::uint64_t DistanceScoreDirection = NavigationSurfaceMaximum + 2;
    inline constexpr std::uint64_t DistanceScoreThreshold = NavigationSurfaceMaximum + 3;

    inline constexpr std::size_t PointAxisBytes = sizeof(std::int64_t);
    inline constexpr std::size_t PointBytes = 3 * PointAxisBytes;

    inline QueryPropertyId AuthoredPointProperty(const std::size_t index) {
        return QueryPropertyId::Create(AuthoredPointFirst + index).Value();
    }

    inline constexpr std::array NativePointCenters{BuiltinQueryContext::QuerierLocation, BuiltinQueryContext::WorldOrigin,
                                                   BuiltinQueryContext::TargetLocation};

    /** @brief Native origin shared by the inert registration and its exact kernels. */
    inline QueryDescriptorOrigin BuiltinOrigin() {
        return {.provider = QueryProviderId::Create(LatticeProvider).Value(), .version = LatticeVersion.minimum};
    }
}  // namespace Horo::AI::Detail::PointQuery

namespace Horo::AI::Detail::PerceptionQuery {
    inline constexpr auto PerceptionProvider = 0x484f524f00030000ULL;
    inline constexpr QueryVersionRange Version{1, 1};
    inline constexpr auto Actor = PerceptionProvider + 1;
    inline constexpr auto Generator = PerceptionProvider + 2;
    inline constexpr auto ConfidenceTest = PerceptionProvider + 3;
    inline constexpr auto CurrentlySensed = PerceptionProvider + 4;

    inline QueryDescriptorOrigin NativeOrigin() {
        return {.provider = QueryProviderId::Create(PerceptionProvider).Value(), .version = Version.minimum};
    }
}  // namespace Horo::AI::Detail::PerceptionQuery
