#pragma once

/** @file RenderLight.h @brief Backend-neutral light values extracted for a render view. */

#include "Horo/Math/SceneMath.h"

#include <cmath>
#include <cstdint>

namespace Horo::Render {
    /** @brief Backend-neutral light families supported by the baseline forward lighting path. */
    enum class RenderLightKind : std::uint8_t {
        Directional,
        Point,
        Spot,
    };

    /**
     * @brief One immutable world-space light value extracted for a render view.
     *
     * Direction points from the light into the scene. Spot cone values are stored
     * as cosines so concrete backends do not reinterpret authored angle units.
     */
    struct RenderLight {
        RenderLightKind kind{RenderLightKind::Directional};
        Math::Vec3 position{};
        Math::Vec3 direction{0.0F, 0.0F, -1.0F};
        Math::Vec3 color{1.0F, 1.0F, 1.0F}; /**< Canonical finite signed scene-linear ACEScg/AP1 RGB; never untagged source RGB. */
        float intensity{1.0F};
        float range{10.0F};
        float innerConeCosine{0.9396926F};
        float outerConeCosine{0.7071068F};
        /** @brief Producer-issued entity generation/index within the scene domain; zero denotes an anonymous legacy value.
         * Clustered/per-draw preparation requires a real nonzero identity before sorting or selection. */
        std::uint64_t stableIdentity{};

        /** @brief Reports finite signed canonical RGB, normalized pose and ordered physical bounds. @return Valid light. */
        [[nodiscard]] bool IsValid() const noexcept {
            using enum RenderLightKind;
            const bool kindValid = kind == Directional || kind == Point || kind == Spot;
            return kindValid && ValidPose() && ValidRadiometry() && ValidRangeAndCone();
        }

    private:
        /** @brief Checks finite world pose and normalized direction. @return Valid renderer pose. */
        [[nodiscard]] bool ValidPose() const noexcept {
            const float length = Math::Length(direction);
            return Math::IsFinite(position) && Math::IsFinite(direction) && std::isfinite(length) &&
                   Math::NearlyEqual(length, 1.0F, 0.001F);
        }

        /** @brief Preserves finite signed AP1 channels while retaining nonnegative physical intensity. @return Valid radiometric values. */
        [[nodiscard]] bool ValidRadiometry() const noexcept {
            return Math::IsFinite(color) && std::isfinite(intensity) && intensity >= 0.0F;
        }

        /** @brief Checks existing finite world range and ordered cone limits. @return Valid attenuation bounds. */
        [[nodiscard]] bool ValidRangeAndCone() const noexcept {
            return std::isfinite(range) && range >= 0.0F && std::isfinite(innerConeCosine) && std::isfinite(outerConeCosine) &&
                   innerConeCosine >= outerConeCosine && innerConeCosine <= 1.0F && outerConeCosine >= -1.0F;
        }
    };

}  // namespace Horo::Render
