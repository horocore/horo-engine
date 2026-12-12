#pragma once
/** @file PhysicsDebugPresentation.h
 * @brief Editor-only value types shared by the projection and the dock. No simulation dependencies.
 */
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Editor {
    /** @brief Stable display order, independent of filters and row counts. */
    enum class PhysicsPaneCategory : std::uint8_t {
        Body,
        Shape,
        Contact,
        Constraint,
        Broadphase,
        Query,
        Pipeline,
        Count
    };
    /** @brief A pair always requires an explicit endpoint. */
    enum class PhysicsPaneEndpoint : std::uint8_t {
        Row,
        First,
        Second
    };

    /** @brief Current publication supplied independently by the host. */
    struct PhysicsPaneStamp final {
        std::uint64_t world{};
        std::uint64_t tick{};
        std::uint64_t revision{};
        [[nodiscard]] bool operator==(const PhysicsPaneStamp &) const noexcept = default;
    };

    /** @brief Technical values and a relative localization key. */
    struct PhysicsDebugTableRow final {
        std::size_t index{};
        std::string primary;
        std::string secondary;
        std::string detailKey;
        std::string value;
    };

    /** @brief One available, empty or unsupported category, including source loss. */
    struct PhysicsPaneSection final {
        bool available{};
        std::uint64_t truncated{};
        std::uint64_t dropped{};
        std::vector<PhysicsDebugTableRow> rows;
    };

    /** @brief Detached, bounded publication. The host retains its exact original snapshot separately for navigation. */
    struct PhysicsDebugPresentation final {
        PhysicsPaneStamp stamp;
        std::array<PhysicsPaneSection, static_cast<std::size_t>(PhysicsPaneCategory::Count)> sections;
    };

    /** @brief Navigation intent names the exact projection, never just a reused row ordinal. */
    struct PhysicsPaneNavigation final {
        std::weak_ptr<const PhysicsDebugPresentation> source;
        PhysicsPaneCategory category{};
        std::size_t index{};
        PhysicsPaneEndpoint endpoint{};
    };

    /** @brief Owner-lane UI handoff. The host clears and drains the optional output once per frame. */
    struct EditorPhysicsDebugFrame final {
        std::shared_ptr<const PhysicsDebugPresentation> observation;
        PhysicsPaneStamp current;
        std::optional<PhysicsPaneNavigation> *requestedSelection{};
    };
}  // namespace Horo::Editor
