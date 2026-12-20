#pragma once

/** @file NetworkPresentationInternal.h
 * @brief Rotation conventions shared by local and remote presentation only.
 */

#include "Horo/Math/SceneMath.h"

#include <initializer_list>

namespace Horo::Network::Detail {
    /** @brief Resolve half-turn blend ties identically for equivalent unit rotations without changing authoritative poses. */
    [[nodiscard]] inline Math::Quaternion CanonicalForBlend(const Math::Quaternion rotation) noexcept {
        for (const float component : {rotation.w, rotation.x, rotation.y, rotation.z}) {
            if (component != 0.0F)
                return component < 0.0F ? Math::Quaternion{-rotation.x, -rotation.y, -rotation.z, -rotation.w} : rotation;
        }
        return rotation;
    }
}  // namespace Horo::Network::Detail
