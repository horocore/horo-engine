#pragma once

/** @file EnvironmentQueryValues.h @brief Stable EQS identities, authored property values and scoring selectors. */

#include "Horo/AI/AIIdentity.h"

#include <cstddef>
#include <cstdint>
#include <variant>
#include <vector>

namespace Horo::AI {
    struct QueryContextIdentityTag;
    struct QueryGeneratorIdentityTag;
    struct QueryTestIdentityTag;
    struct QueryPropertyIdentityTag;
    struct QueryProviderIdentityTag;

    /** @brief Stable context type identity. */
    using QueryContextId = AiStableIdentity<QueryContextIdentityTag>;
    /** @brief Stable generator descriptor identity. */
    using QueryGeneratorId = AiStableIdentity<QueryGeneratorIdentityTag>;
    /** @brief Stable test descriptor identity. */
    using QueryTestId = AiStableIdentity<QueryTestIdentityTag>;
    /** @brief Stable property identity within one stage descriptor. */
    using QueryPropertyId = AiStableIdentity<QueryPropertyIdentityTag>;
    /** @brief Stable identity of a native, script, or package descriptor provider. */
    using QueryProviderId = AiStableIdentity<QueryProviderIdentityTag>;

    /** @brief Immutable canonical property value; byte payloads are validated and bounded before capture. */
    using QueryPropertyData = std::variant<bool, std::int64_t, std::uint64_t, double, std::vector<std::byte>>;

    /** @brief One authored property keyed only by its stable identity. */
    struct QueryPropertyValue final {
        QueryPropertyId id;
        QueryPropertyData value;

        bool operator==(const QueryPropertyValue &) const = default;
    };

    /** @brief Response shape applied after mapping a finite metric into the declared range. */
    enum class QueryScoreCurve : std::uint8_t {
        Linear,
        SmoothStep,
        Threshold,
        Count
    };

    /** @brief Metric preference before applying the response curve. */
    enum class QueryScoreDirection : std::uint8_t {
        Higher,
        Lower,
        Count
    };
}  // namespace Horo::AI
