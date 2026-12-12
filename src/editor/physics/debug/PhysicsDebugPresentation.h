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
        Character,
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

    /** @brief Stable correlation key. A local slot alone cannot follow a controller through Play replacement. */
    struct CharacterPaneKey final {
        std::uint64_t physicsWorld{};
        std::uint64_t characterWorld{};
        std::uint64_t scene{};
        std::uint64_t object{};
        std::uint64_t component{};
        std::uint32_t entity{};
        std::uint32_t entityGeneration{};
        std::uint32_t slot{};
        std::uint32_t generation{};
        [[nodiscard]] bool operator==(const CharacterPaneKey &) const noexcept = default;
    };

    /** @brief One controller's last committed movement, with explicit age and retention bounds. */
    struct CharacterPaneDetails final {
        CharacterPaneKey key;
        std::uint64_t sourceTick{};
        std::uint64_t age{};
        std::uint64_t stateRevision{};
        std::size_t probes{};
        std::uint32_t probeCapacity{};
        std::uint32_t omittedProbes{};
        std::uint32_t omittedContacts{};
        std::optional<std::uint32_t> contacts;
        std::optional<float> slopeDegrees;
        std::optional<std::string> platform;
        bool truncated{};
        [[nodiscard]] bool operator==(const CharacterPaneDetails &) const = default;
    };

    /** @brief Technical values and a relative localization key. */
    struct PhysicsDebugTableRow final {
        std::size_t index{};
        std::string primary;
        std::string secondary;
        std::string detailKey;
        std::string value;
        std::optional<CharacterPaneDetails> character{};
        [[nodiscard]] bool operator==(const PhysicsDebugTableRow &) const = default;
    };

    /** @brief One available, empty or unsupported category, including source loss. */
    struct PhysicsPaneSection final {
        bool available{};
        std::uint64_t truncated{};
        std::uint64_t dropped{};
        std::vector<PhysicsDebugTableRow> rows;

        /** @brief Follow only one exact, still-visible controller across a fixed step. */
        [[nodiscard]] std::optional<std::size_t> FindCharacter(const CharacterPaneKey &key) const noexcept {
            if (!available || !key.physicsWorld || !key.characterWorld || !key.scene || !key.object || !key.component || !key.generation ||
                !key.entityGeneration)
                return {};
            std::optional<std::size_t> match;
            for (std::size_t index = 0; index < rows.size(); ++index) {
                if (!rows[index].character || rows[index].character->key != key)
                    continue;
                if (match)
                    return {};
                match = index;
            }
            return match;
        }

        [[nodiscard]] bool operator==(const PhysicsPaneSection &) const = default;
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
