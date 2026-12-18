#pragma once

/** @file VfxParticleVisual.h @brief Shared admission and extraction for direct and spawned CPU emitters. */

#include "Horo/Runtime/Render/RenderWorldSnapshot.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace Horo::Vfx::Detail {
    /** @brief The same material and strip restrictions apply before either owner reserves frame storage. */
    inline bool ValidVisual(const auto &recipe, Render::VfxPrimitiveTopology topology, bool translucent) noexcept {
        if (!recipe.atlasColumns || !recipe.atlasRows || recipe.atlasColumns > 256 || recipe.atlasRows > 256 ||
            !std::isfinite(recipe.softDepthRange) || recipe.softDepthRange < 0 || recipe.softDepthRange > 1 ||
            (recipe.softDepthRange > 0 && !translucent))
            return false;
        if (topology == Render::VfxPrimitiveTopology::InstancedMesh)
            return recipe.atlasColumns == 1 && recipe.atlasRows == 1;
        return topology != Render::VfxPrimitiveTopology::RibbonStrip ||
               (std::isfinite(recipe.ribbonBreakDistance) && recipe.ribbonBreakDistance > 0 && !recipe.mesh.IsValid());
    }

    /** @brief A single cell needs no age stream. Atlas frames use the committed simulation age. */
    inline bool SampleLifetime(const auto &recipe, const auto &source, std::uint32_t particle, float &fraction) noexcept {
        fraction = 0;
        if (recipe.atlasColumns == 1 && recipe.atlasRows == 1)
            return true;
        const auto age = source.age[particle];
        const auto limit = source.maximumAge[particle];
        if (!std::isfinite(age) || !std::isfinite(limit) || age < 0 || limit <= 0)
            return false;
        fraction = std::min(age, limit) / limit;
        return true;
    }

    /** @brief Compact the frame-owned sample copy in place. Dense pool indices may change after retirement.
     * Consecutive IDs form a strip. Missing samples, resets and teleports start a new strip.
     */
    inline std::uint32_t BuildRibbon(std::span<Render::VfxRenderInstance> samples, float breakDistance) noexcept {
        std::ranges::sort(samples, {}, &Render::VfxRenderInstance::particle);
        std::uint32_t written{};
        for (std::size_t index = 1; index < samples.size(); ++index) {
            const auto &start = samples[index - 1];
            const auto &end = samples[index];
            if (end.particle - start.particle != 1)
                continue;
            const auto axis = end.position - start.position;
            const float length = Math::Length(axis);
            if (!std::isfinite(length) || length <= Math::DefaultEpsilon || length > breakDistance)
                continue;
            auto segment = end;
            segment.position = start.position + axis * 0.5F;
            segment.ribbonAxis = axis;
            segment.size.y = length;
            samples[written++] = segment;
        }
        return written;
    }

}  // namespace Horo::Vfx::Detail
