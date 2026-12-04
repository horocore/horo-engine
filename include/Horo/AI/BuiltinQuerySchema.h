#pragma once

/** @file BuiltinQuerySchema.h @brief Inert built-in environment query descriptors. */

#include "Horo/AI/EnvironmentQuerySchema.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Horo::AI {
    /** @brief Reserved built-in context identities, independent of authored display names. */
    enum class BuiltinQueryContext : std::uint8_t {
        Querier,
        Target,
        QuerierLocation,
        TargetLocation,
        WorldOrigin,
        Group,
        Count,
    };

    /** @brief Returns the reserved non-zero identity of a built-in context. @param kind Built-in kind. @return ID or invalid ID. */
    [[nodiscard]] QueryContextId BuiltinQueryContextId(BuiltinQueryContext kind);

    /** @brief Supplies inert built-in descriptors for explicit schema composition. @return Six stable version-one descriptors. */
    [[nodiscard]] std::array<QueryContextDescriptor, 6> BuiltinQueryContextDescriptors();

    inline constexpr std::size_t MaximumBuiltinAuthoredQueryPoints = EnvironmentQuerySchemaLimits::PropertiesPerStage;

    /** @brief Inert native actor, perceived-entity generator and visibility test descriptors. */
    struct BuiltinPerceptionQueryDescriptors final {
        QueryItemTypeDescriptor item;
        QueryGeneratorDescriptor generator;
        QueryTestDescriptor test;
    };

    /** @brief Returns the native Perception descriptors without reading any observation. */
    [[nodiscard]] BuiltinPerceptionQueryDescriptors DescribeBuiltinPerceptionQuery();

    /**
     * @brief Captures the registered native point-lattice provider and existing built-in context descriptors.
     * @return Immutable validated registry or the owning descriptor diagnostic.
     * @details Composition owns this registry. Capturing metadata performs no Scene access or execution.
     */
    [[nodiscard]] Result<QuerySchemaRegistry> CaptureBuiltinQuerySchema();

    /** @brief Adds host-admitted point context descriptors to the built-in generator and distance test choices.
     * @param locationContexts Additional descriptors whose paired providers return canonical world coordinates.
     * @return The inert combined registry or a typed identity, version, or capacity error. No provider is invoked.
     */
    [[nodiscard]] Result<QuerySchemaRegistry> CaptureBuiltinQuerySchema(std::span<const QueryContextDescriptor> locationContexts);

    /** @brief Composes explicit gameplay test descriptors with the built-in inventory during cold admission. */
    [[nodiscard]] Result<QuerySchemaRegistry> CaptureBuiltinQuerySchema(std::span<const QueryContextDescriptor> locationContexts,
                                                                        std::span<const QueryTestDescriptor> gameplayTests);
}  // namespace Horo::AI
