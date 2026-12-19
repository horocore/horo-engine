#pragma once
/** @file ReplicationInspectorProjection.h
 * @brief Detached editor evidence for replication registrations. No source leases or runtime adapters.
 */
#include "Horo/Foundation/Paths.h"
#include "Horo/Network/ReplicationDeclarationPolicy.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Editor {
    /** @brief Type IDs from different registries never alias each other. */
    enum class ReplicationInspectorOwner : std::uint8_t {
        Component,
        Behavior
    };

    /** @brief Descriptor-only evidence. Defaults and live field values are intentionally absent. */
    struct ReplicationInspectorField final {
        Network::FieldId id;
        Network::ReplicationValueTypeId valueType;
        Network::ReplicationCodecId codec;
        Network::ReplicationSchemaVersion introducedVersion;
        Network::ReplicationCondition condition;
        Network::ReplicationFieldRequirement requirement;
        Network::ReplicationWritePolicy writePolicy;
        Network::ReplicationFieldLimits limits;
        std::optional<Network::ReplicationConditionId> customCondition;
    };

    /** @brief Exact component or behavior binding copied from a frozen registration. */
    struct ReplicationInspectorSchema final {
        ReplicationInspectorOwner kind{};
        std::string typeId;
        bool scripted{};
        Network::ReplicationSchemaId id;
        Network::ReplicationSchemaVersion version;
        Network::ReplicationCompatibilityRange compatibility;
        std::string module;
        std::vector<ReplicationInspectorField> fields;
        std::optional<ProjectPath> scriptSource{};        /**< Exact project-relative Lua source when known. */
        std::vector<Network::FieldId> tombstonedFields{}; /**< Canonical retired IDs, permanently unavailable for reuse. */
    };

    /** @brief Immutable after publication. Diagnostics can refer to declarations with no loaded owner. */
    struct ReplicationInspectorProjection final {
        bool stale{};     /**< Source or replacement failure. Prior rows are not current. */
        bool failed{};    /**< Structural or blocking declaration failure. */
        bool duplicate{}; /**< Multiple registrations claimed the same schema identity. */
        bool overflow{};  /**< Inspection diagnostics were truncated. */
        std::vector<ReplicationInspectorSchema> schemas;
        std::vector<Network::ReplicationDeclarationDiagnostic> diagnostics;
        bool rejectedLuaCandidate{}; /**< Diagnostics belong to one rejected Lua replacement, never the active generation. */
    };
}  // namespace Horo::Editor
