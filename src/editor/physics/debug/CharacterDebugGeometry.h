#pragma once

/** @file CharacterDebugGeometry.h
 * @brief Allocation-free editor line lists built entirely from detached Character evidence.
 */

#include "Horo/Physics/CharacterDebugSnapshot.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Horo::Editor {
    /** @brief One independently selectable overlay. Probes excludes the separate GroundProbes and Step layers. */
    enum class CharacterDebugLayer : std::uint8_t {
        Capsule,
        GroundProbes,
        Probes,
        Contacts,
        Normals,
        Slope,
        Step,
        Platform
    };

    /** @brief Unavailable means no drawable evidence for this layer. Stale and Invalid never return positions. */
    enum class CharacterDebugGeometryStatus : std::uint8_t {
        Ready,
        Unavailable,
        Stale,
        Invalid
    };

    /** @brief One synchronous build. The host supplies the exact current selection and publication fence separately. */
    struct CharacterDebugGeometryRequest final {
        const Character::CharacterDebugSnapshot *snapshot{};
        Character::CharacterDebugSnapshotIdentity expected;
        CharacterDebugLayer layer{CharacterDebugLayer::Capsule};
        std::uint64_t maximumAgeTicks{}; /**< Zero accepts only a source at the observation tick. */
    };

    /** @brief One world-space line list with separate source and output loss reporting. */
    struct CharacterDebugGeometry final {
        CharacterDebugGeometryStatus status{CharacterDebugGeometryStatus::Unavailable};
        std::span<const Math::Vec3> positions{}; /**< Consecutive start/end pairs borrowing only the caller's storage. */
        std::size_t requiredVertexCount{};       /**< Exact endpoint count before output truncation. */
        bool outputTruncated{};
        bool evidenceLimited{};            /**< The capture or the producer omitted relevant evidence. */
        std::optional<float> slopeDegrees; /**< Committed support slope, only on the Slope layer. */
        std::optional<bool> sliding;       /**< Committed slope continuation, even without walkable support geometry. */
        std::optional<bool> stepApplied;   /**< Committed Step collision flag, never inferred from probe hits. */
    };

    /**
     * @brief Emits finite line pairs in Horo meters without accessing scene, simulation or renderer state.
     * @param request Immutable snapshot, current publication fence, selected layer and permitted source age.
     * @param storage Caller-owned endpoint capacity. An odd spare vertex remains untouched.
     * @return Geometry and coverage. A zero-capacity build still measures the required vertex count.
     */
    [[nodiscard]] CharacterDebugGeometry BuildCharacterDebugGeometry(const CharacterDebugGeometryRequest &request,
                                                                     std::span<Math::Vec3> storage) noexcept;
}  // namespace Horo::Editor
