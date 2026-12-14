#pragma once

/**
 * @file VfxGraphSource.h
 * @brief Bounded V1 source topology shared by effect import and offline cook preparation.
 */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/Result.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Horo::Application {
    /** @brief Source contexts in synchronous dependency order. */
    enum class EffectGraphContext : std::uint8_t {
        Spawn,
        Update,
        Output
    };

    /** @brief Exact V1 wire semantics. No implicit conversions or delayed events. */
    enum class EffectPortType : std::uint8_t {
        Particles,
        Scalar,
        Vector,
        Color
    };

    /** @brief A stable input or output slot declared by the selected provider. */
    struct EffectPortSchema final {
        std::uint32_t id{};
        EffectPortType type{};
        bool required{}; /**< Only input ports can require a connection. */
    };

    /** @brief Exact host-installed node signature. Type identities are unique within the pinned catalog. */
    struct EffectNodeSchema final {
        std::uint32_t type{};
        std::uint32_t version{};
        EffectGraphContext context{};
        std::vector<EffectPortSchema> inputs;
        std::vector<EffectPortSchema> outputs;
    };

    /** @brief Authored node and one-based source line. Port definitions always come from the host. */
    struct EffectGraphNode final {
        std::uint32_t id{};
        std::uint32_t type{};
        std::uint32_t version{};
        EffectGraphContext context{};
        std::uint32_t line{};
    };

    /** @brief Single synchronous connection with document navigation evidence. */
    struct EffectGraphConnection final {
        std::uint32_t sourceNode{}, sourcePort{};
        std::uint32_t targetNode{}, targetPort{};
        std::uint32_t line{};
    };

    /** @brief Owned topology from the bounded graph decoder. It has no executable representation. */
    struct EffectGraphSource final {
        static constexpr std::uint32_t Version = 1;
        static constexpr std::size_t MaximumNodes = 1024;
        static constexpr std::size_t MaximumConnections = 4096;
        static constexpr std::size_t MaximumPortsPerDirection = 32;
        std::uint32_t version{};
        std::vector<EffectGraphNode> nodes;
        std::vector<EffectGraphConnection> connections;
    };

    /**
     * @brief Validates synchronous topology before accepting an import or lowering an effect.
     * @param graph Immutable decoded source, borrowed only during this call.
     * @param catalog Host-selected signatures, at most MaximumNodes types.
     * @param cancellation Stop signal rechecked during validation and ordering.
     * @return Stable node IDs in dependency order or a typed rejection with source evidence when available.
     */
    [[nodiscard]] Result<std::vector<std::uint32_t>> PlanEffectGraph(const EffectGraphSource &graph,
                                                                     std::span<const EffectNodeSchema> catalog,
                                                                     const CancellationToken &cancellation = {});
}  // namespace Horo::Application
