#pragma once

/**
 * @file SerializedComponent.h
 * @brief Bounded persistent payload for project-owned gameplay components.
 */

#include "Horo/Foundation/Result.h"
#include "Horo/Gameplay/ComponentTypeId.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Horo::Gameplay {
    inline constexpr std::size_t MaximumSerializedComponentBytes = 1024 * 1024;
    inline constexpr std::size_t MaximumSerializedComponentsPerObject = 128;

    /** @brief Encoding of the opaque persistent payload retained when project code is unavailable. */
    enum class ComponentPayloadEncoding : std::uint8_t {
        CanonicalJson,
    };

    /** @brief Persistent component envelope independent from native C++ layout and module lifetime. */
    struct SerializedComponent {
        ComponentTypeId typeId;
        std::uint32_t schemaVersion{1};
        ComponentPayloadEncoding encoding{ComponentPayloadEncoding::CanonicalJson};
        std::vector<std::byte> payload;
        [[nodiscard]] bool operator==(const SerializedComponent &) const noexcept = default;
    };

    /**
     * @brief Validates a persistent component envelope without requiring project code.
     * @param component Candidate opaque payload.
     * @return Success or a stable bounded-data error.
     */
    [[nodiscard]] Result<void> ValidateSerializedComponent(const SerializedComponent &component);

    /**
     * @brief Validates one bounded, duplicate-free serialized component set.
     * @param components Opaque envelopes authored on one scene object.
     * @return Success or a stable bounded-data error.
     */
    [[nodiscard]] Result<void> ValidateSerializedComponents(std::span<const SerializedComponent> components);
}  // namespace Horo::Gameplay
