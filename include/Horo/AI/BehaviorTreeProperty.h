#pragma once

/** @file BehaviorTreeProperty.h @brief Detached authored behavior-tree property values and identities. */

#include "Horo/AI/AIIdentity.h"

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace Horo::AI {
    struct BehaviorTreeNodeIdentityTag;
    struct BehaviorTreePropertyIdentityTag;

    /** @brief Stable authored identity of one behavior-tree node. */
    using BehaviorTreeNodeId = Foundation::Detail::NonZeroId64<BehaviorTreeNodeIdentityTag, AIErrors::IdentityInvalid>;
    /** @brief Stable authored identity of one node property. */
    using BehaviorTreePropertyId = Foundation::Detail::NonZeroId64<BehaviorTreePropertyIdentityTag, AIErrors::IdentityInvalid>;

    /** @brief Persisted property representation, including an opaque unknown form. */
    enum class BehaviorTreePropertyKind : std::uint8_t {
        Boolean,
        SignedInteger,
        Scalar,
        String,
        NodeReference,
        Opaque,
        QueryOutput,
        Count,
    };

    /** @brief Versioned bytes preserved when a property type is unavailable locally. */
    struct BehaviorTreeOpaqueProperty final {
        std::uint32_t contractVersion{1};
        std::vector<std::uint8_t> bytes;

        [[nodiscard]] bool operator==(const BehaviorTreeOpaqueProperty &) const = default;
    };

    /** @brief Authored query result identity and Blackboard output of a Decision task. */
    struct BehaviorTreeQueryOutput final {
        QueryId query;
        QueryResultSchemaId result;
        std::uint32_t resultVersion{};
        QueryItemTypeId item;
        BlackboardKeyId key;
        std::uint64_t timeoutTicks{};

        /** @brief Checks the durable identities and finite deadline before semantic admission. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return query.IsValid() && result.IsValid() && resultVersion != 0 && item.IsValid() && key.IsValid() && timeoutTicks != 0;
        }

        [[nodiscard]] bool operator==(const BehaviorTreeQueryOutput &) const = default;
    };

    /** @brief Closed scalar/opaque value carrier for one semantic node property. */
    using BehaviorTreePropertyValue = std::variant<std::monostate, bool, std::int64_t, double, std::string, BehaviorTreeNodeId,
                                                   BehaviorTreeOpaqueProperty, BehaviorTreeQueryOutput>;

    /** @brief Stable typed property whose display name is never used as identity. */
    struct BehaviorTreeProperty final {
        BehaviorTreePropertyId id;
        std::string displayName;
        BehaviorTreePropertyKind kind{BehaviorTreePropertyKind::Boolean};
        BehaviorTreePropertyValue value{};

        [[nodiscard]] bool operator==(const BehaviorTreeProperty &) const noexcept = default;
    };
}  // namespace Horo::AI
